#include "stdafx.h"
#include "SljitRecompilerOps.h"
#include "FaultRedirect.h"
#include "SljitHelpers.h"
#include <Project64-core/ExceptionHandler.h>
#include <Project64-core/N64System/CompareLog.h>
#include <Project64-core/N64System/Mips/MemoryVirtualMem.h>
#include <Project64-core/N64System/Mips/Register.h>
#include <Project64-core/N64System/N64System.h>
#include <Project64-core/N64System/Recompiler/CodeBlock.h>
#include <Project64-core/N64System/Recompiler/CodeSection.h>
#include <Project64-core/N64System/Recompiler/RecompilerMemory.h>
#include <Project64-core/N64System/SystemGlobals.h>

#include <algorithm>

bool DelaySlotEffectsCompare(uint32_t PC, uint32_t Reg1, uint32_t Reg2);
extern uint8_t RamProducingEntropyBits;

namespace
{
    constexpr sljit_s32 Base = SLJIT_S0;
    constexpr sljit_s32 TempCount = 4;
    constexpr sljit_s32 SavedCount = SLJIT_NUMBER_OF_SAVED_REGISTERS;
    constexpr sljit_s32 ScratchCount = SLJIT_NUMBER_OF_SCRATCH_REGISTERS;

    // The first saved register is Base, the first scratch registers are temporaries
    constexpr size_t SavedSlots = SavedCount - 1;
    constexpr sljit_s32 FloatTempCount = 1;
    constexpr sljit_s32 FloatCount = SLJIT_NUMBER_OF_SCRATCH_FLOAT_REGISTERS;
    constexpr size_t SlotCount[CRegInfo::BankCount] =
    {
        SavedSlots + ScratchCount - TempCount,
        FloatCount - FloatTempCount,
    };
    static_assert(SlotCount[CRegInfo::Gpr] >= 4 && SlotCount[CRegInfo::Fpr] >= 4, "An opcode needs up to three cached registers");
    static_assert(SlotCount[CRegInfo::Gpr] <= CRegInfo::MaxSlots && SlotCount[CRegInfo::Fpr] <= CRegInfo::MaxSlots, "Too many registers");
    constexpr CRegInfo::Bank Banks[] = { CRegInfo::Gpr, CRegInfo::Fpr };

    // Values kept over a delay slot
    constexpr sljit_sw LocalCondition = 0;
    constexpr sljit_sw LocalTarget = 8;
    constexpr sljit_s32 LocalBytes = 16;

    constexpr uint32_t NoPC = (uint32_t)-1;

    bool LoadOpcode(uint32_t PC, OPCODE & Opcode)
    {
        return g_MMU->LW_VAddr(PC, Opcode.Hex);
    }

    uint32_t RelativeTarget(uint32_t PC, OPCODE Opcode)
    {
        return PC + ((int16_t)Opcode.offset << 2) + 4;
    }

    uint32_t WrittenRegister(OPCODE Opcode)
    {
        switch (Opcode.op)
        {
        case R4300i_SPECIAL:
            return Opcode.rd;
        case R4300i_CP0:
            return Opcode.rs == R4300i_COP0_MF || Opcode.rs == R4300i_COP0_DMF ? Opcode.rt : 0;
        case R4300i_CP1:
            return Opcode.fmt == R4300i_COP1_MF || Opcode.fmt == R4300i_COP1_DMF || Opcode.fmt == R4300i_COP1_CF ? Opcode.rt : 0;
        case R4300i_LL:
        case R4300i_LD:
        case R4300i_SC:
            return Opcode.rt;
        }
        const bool Immediate = Opcode.op >= R4300i_ADDI && Opcode.op <= R4300i_LUI;
        const bool Load = Opcode.op >= R4300i_DADDI && Opcode.op <= R4300i_LWU;
        return Immediate || Load ? Opcode.rt : 0;
    }

    // DelaySlotEffectsCompare() does not know all opcodes that write a register
    bool DelaySlotWrites(uint32_t PC, uint32_t Reg1, uint32_t Reg2)
    {
        OPCODE Opcode;
        if (!LoadOpcode(PC + 4, Opcode))
        {
            return true;
        }
        const uint32_t Written = WrittenRegister(Opcode);
        return Written != 0 && (Written == Reg1 || Written == Reg2);
    }

    // The page of the stack is only looked up when register 29 gets another value
    bool UsesStackPointer(OPCODE Opcode)
    {
        if (Opcode.base != 29 || !g_System->bFastSP())
        {
            return false;
        }
        switch (Opcode.op)
        {
        case R4300i_LB:
        case R4300i_LBU:
        case R4300i_LH:
        case R4300i_LHU:
        case R4300i_LW:
        case R4300i_LWU:
        case R4300i_LD:
        case R4300i_LWL:
        case R4300i_LWR:
        case R4300i_SWL:
        case R4300i_SWR:
        case R4300i_LWC1:
        case R4300i_LDC1:
        case R4300i_SB:
        case R4300i_SH:
        case R4300i_SW:
        case R4300i_SD:
        case R4300i_SWC1:
        case R4300i_SDC1:
            return true;
        }
        return false;
    }

    uint32_t ReadRegisters(OPCODE Opcode)
    {
        const uint32_t Rs = 1u << Opcode.rs, Rt = 1u << Opcode.rt;
        switch (Opcode.op)
        {
        case R4300i_SPECIAL:
            return Rs | Rt;
        case R4300i_CP0:
            return Opcode.rs == R4300i_COP0_MT || Opcode.rs == R4300i_COP0_DMT ? Rt : 0;
        case R4300i_CP1:
            return Opcode.fmt == R4300i_COP1_MT || Opcode.fmt == R4300i_COP1_DMT || Opcode.fmt == R4300i_COP1_CT ? Rt : 0;
        case R4300i_J:
        case R4300i_JAL:
        case R4300i_LUI:
            return 0;
        case R4300i_BEQ:
        case R4300i_BNE:
        case R4300i_BEQL:
        case R4300i_BNEL:
        case R4300i_LWL:
        case R4300i_LWR:
        case R4300i_LDL:
        case R4300i_LDR:
        case R4300i_SB:
        case R4300i_SH:
        case R4300i_SWL:
        case R4300i_SW:
        case R4300i_SDL:
        case R4300i_SDR:
        case R4300i_SWR:
        case R4300i_SC:
        case R4300i_SD:
            return Rs | Rt;
        }
        return Rs;
    }

    struct FloatOperands
    {
        uint8_t Read[2];
        uint8_t Written;
    };

    // Opcodes left to the interpreter are not included, they do not use the cache
    FloatOperands FloatRegisters(OPCODE Opcode)
    {
        const bool Double = Opcode.fmt == R4300i_COP1_D || Opcode.fmt == R4300i_COP1_L;
        const uint8_t Fs = CRegInfo::FprId(Opcode.fs, Double), Ft = CRegInfo::FprId(Opcode.ft, Double);
        switch (Opcode.op)
        {
        case R4300i_LWC1: return { {}, CRegInfo::FprId(Opcode.ft, false) };
        case R4300i_LDC1: return { {}, CRegInfo::FprId(Opcode.ft, true) };
        case R4300i_SWC1: return { { CRegInfo::FprId(Opcode.ft, false) }, 0 };
        case R4300i_SDC1: return { { CRegInfo::FprId(Opcode.ft, true) }, 0 };
        case R4300i_CP1: break;
        default: return {};
        }
        switch (Opcode.fmt)
        {
        case R4300i_COP1_MF: return { { CRegInfo::FprId(Opcode.fs, false) }, 0 };
        case R4300i_COP1_DMF: return { { CRegInfo::FprId(Opcode.fs, true) }, 0 };
        case R4300i_COP1_MT: return { {}, CRegInfo::FprId(Opcode.fs, false) };
        case R4300i_COP1_DMT: return { {}, CRegInfo::FprId(Opcode.fs, true) };
        case R4300i_COP1_S:
        case R4300i_COP1_D:
        case R4300i_COP1_W:
        case R4300i_COP1_L:
            break;
        default: return {};
        }
        if (Opcode.funct >= R4300i_COP1_FUNCT_C_F)
        {
            return { { Fs, Ft }, 0 };
        }
        switch (Opcode.funct)
        {
        case R4300i_COP1_FUNCT_ADD:
        case R4300i_COP1_FUNCT_SUB:
        case R4300i_COP1_FUNCT_MUL:
        case R4300i_COP1_FUNCT_DIV:
            return { { Fs, Ft }, CRegInfo::FprId(Opcode.fd, Double) };
        case R4300i_COP1_FUNCT_SQRT:
        case R4300i_COP1_FUNCT_ABS:
        case R4300i_COP1_FUNCT_MOV:
        case R4300i_COP1_FUNCT_NEG:
            return { { Fs }, CRegInfo::FprId(Opcode.fd, Double) };
        case R4300i_COP1_FUNCT_TRUNC_W:
        case R4300i_COP1_FUNCT_CVT_W:
        case R4300i_COP1_FUNCT_CVT_S:
            return { { Fs }, CRegInfo::FprId(Opcode.fd, false) };
        case R4300i_COP1_FUNCT_CVT_D:
            return { { Fs }, CRegInfo::FprId(Opcode.fd, true) };
        }
        return {};
    }

    bool DelaySlotSetsCondition(uint32_t PC)
    {
        OPCODE Opcode;
        if (!LoadOpcode(PC + 4, Opcode))
        {
            return true;
        }
        return Opcode.op == R4300i_CP1 && (Opcode.fmt == R4300i_COP1_S || Opcode.fmt == R4300i_COP1_D || Opcode.fmt == R4300i_COP1_CT);
    }
}

CSljitRecompilerOps::~CSljitRecompilerOps()
{
    if (m_Compiler != nullptr)
    {
        sljit_free_compiler(m_Compiler);
    }
}

// Operands

CSljitRecompilerOps::Operand CSljitRecompilerOps::State(const void * Member)
{
    return { SLJIT_MEM1(Base), (const uint8_t *)Member - g_System->StateBase() };
}

CSljitRecompilerOps::Operand CSljitRecompilerOps::Src(uint32_t Reg)
{
    if (Reg == 0)
    {
        return Imm(0);
    }
    if (!m_CacheRegisters)
    {
        return State(&g_Reg->m_GPR[Reg]);
    }
    size_t Slot = m_RegWorkingSet.Find(CRegInfo::Gpr, Reg);
    if (Slot == CRegInfo::NoSlot)
    {
        Slot = Allocate(CRegInfo::Gpr, Reg);
        LoadSlot(m_RegWorkingSet, CRegInfo::Gpr, Slot);
    }
    m_RegWorkingSet.Touch(CRegInfo::Gpr, Slot);
    return Host(HostReg(CRegInfo::Gpr, Slot));
}

/*
 * The host register to compute the new value of an N64 register in. It keeps
 * the old value until then if the register was cached before. Has to be called
 * after Src(), and followed by a commit.
 */
sljit_s32 CSljitRecompilerOps::Dest(uint32_t Reg)
{
    if (!m_CacheRegisters || Reg == 0)
    {
        return SLJIT_R0;
    }
    size_t Slot = m_RegWorkingSet.Find(CRegInfo::Gpr, Reg);
    if (Slot == CRegInfo::NoSlot)
    {
        Slot = Allocate(CRegInfo::Gpr, Reg);
    }
    m_RegWorkingSet.Touch(CRegInfo::Gpr, Slot);
    return HostReg(CRegInfo::Gpr, Slot);
}

void CSljitRecompilerOps::Commit(uint32_t Reg, sljit_s32 HostReg)
{
    if (m_CacheRegisters)
    {
        m_RegWorkingSet.m_Slots[CRegInfo::Gpr][m_RegWorkingSet.Find(CRegInfo::Gpr, Reg)].Dirty = true;
        if (Reg == 29)
        {
            DropStackPointer();
        }
        return;
    }
    Op1(SLJIT_MOV, State(&g_Reg->m_GPR[Reg]), Host(HostReg));
}

void CSljitRecompilerOps::CommitSigned32(uint32_t Reg, sljit_s32 HostReg)
{
    Op1(SLJIT_MOV_S32, Host(HostReg), Host(HostReg));
    Commit(Reg, HostReg);
}

// Register cache

sljit_s32 CSljitRecompilerOps::HostReg(Bank Type, size_t Slot)
{
    if (Type == CRegInfo::Fpr)
    {
        return SLJIT_FR(FloatTempCount + (sljit_s32)Slot);
    }
    // Registers that survive calls come first
    return Slot < SavedSlots ? SLJIT_S((sljit_s32)Slot + 1) : SLJIT_R(TempCount + (sljit_s32)(Slot - SavedSlots));
}

size_t CSljitRecompilerOps::Allocate(Bank Type, uint32_t Reg)
{
    CRegInfo::SLOT * Slots = m_RegWorkingSet.m_Slots[Type];
    auto Release = [&](size_t Slot)
    {
        if (Slots[Slot].Dirty)
        {
            StoreSlot(m_RegWorkingSet, Type, Slot);
        }
        Slots[Slot] = CRegInfo::SLOT();
    };

    for (size_t Slot = 0; Type == CRegInfo::Fpr && Slot < SlotCount[Type]; Slot++)
    {
        if (Slots[Slot].Reg != 0 && CRegInfo::FprConflict(Slots[Slot].Reg, Reg))
        {
            Release(Slot);
        }
    }

    size_t Oldest = 0;
    for (size_t Slot = 0; Slot < SlotCount[Type]; Slot++)
    {
        if (Slots[Slot].Reg == 0)
        {
            Oldest = Slot;
            break;
        }
        if (Slots[Slot].LastUse < Slots[Oldest].LastUse)
        {
            Oldest = Slot;
        }
    }
    Release(Oldest);
    Slots[Oldest].Reg = (uint8_t)Reg;
    return Oldest;
}

void CSljitRecompilerOps::StoreSlot(const CRegInfo & RegSet, Bank Type, size_t Slot)
{
    const uint32_t Reg = RegSet.m_Slots[Type][Slot].Reg;
    if (Type == CRegInfo::Gpr)
    {
        if (Reg == CRegInfo::StackPointer)
        {
            return;
        }
        Op1(SLJIT_MOV, State(&g_Reg->m_GPR[Reg]), Host(HostReg(Type, Slot)));
        return;
    }
    const bool Double = CRegInfo::FprIsDouble(Reg);
    Fop1(Double ? SLJIT_MOV_F64 : SLJIT_MOV_F32, FprMemory(CRegInfo::FprNumber(Reg), Double, SLJIT_R3), Host(HostReg(Type, Slot)));
}

void CSljitRecompilerOps::LoadSlot(const CRegInfo & RegSet, Bank Type, size_t Slot)
{
    const uint32_t Reg = RegSet.m_Slots[Type][Slot].Reg;
    if (Type == CRegInfo::Gpr)
    {
        if (Reg == CRegInfo::StackPointer)
        {
            EmitStackPointer(HostReg(Type, Slot), State(&g_Reg->m_GPR[29]));
            return;
        }
        Op1(SLJIT_MOV, Host(HostReg(Type, Slot)), State(&g_Reg->m_GPR[Reg]));
        return;
    }
    const bool Double = CRegInfo::FprIsDouble(Reg);
    Fop1(Double ? SLJIT_MOV_F64 : SLJIT_MOV_F32, Host(HostReg(Type, Slot)), FprMemory(CRegInfo::FprNumber(Reg), Double, SLJIT_R3));
}

void CSljitRecompilerOps::MoveSlot(Bank Type, size_t To, size_t From)
{
    if (Type == CRegInfo::Gpr)
    {
        Op1(SLJIT_MOV, Host(HostReg(Type, To)), Host(HostReg(Type, From)));
    }
    else
    {
        Fop1(SLJIT_MOV_F64, Host(HostReg(Type, To)), Host(HostReg(Type, From)));
    }
    m_RegWorkingSet.m_Slots[Type][To] = m_RegWorkingSet.m_Slots[Type][From];
    m_RegWorkingSet.m_Slots[Type][From] = CRegInfo::SLOT();
}

void CSljitRecompilerOps::DropStackPointer()
{
    const size_t Slot = m_RegWorkingSet.Find(CRegInfo::Gpr, CRegInfo::StackPointer);
    if (Slot != CRegInfo::NoSlot)
    {
        m_RegWorkingSet.m_Slots[CRegInfo::Gpr][Slot] = CRegInfo::SLOT();
    }
}

/*
 * A stack without a TLB entry gets an address that nothing is ever mapped to.
 * The accesses then fault, and the interpreter raises the exception. The write
 * map is used because a page that can be written can also be read.
 */
void CSljitRecompilerOps::EmitStackPointer(sljit_s32 HostReg, Operand Register)
{
    constexpr uint32_t UnusedPhysicalAddress = 0x0C000000;

    Op1(SLJIT_MOV_U32, Host(SLJIT_R1), Register);
    Op2(SLJIT_LSHR, Host(SLJIT_R0), Host(SLJIT_R1), Imm(12));
    Op2(SLJIT_ADD, Host(SLJIT_R0), Host(SLJIT_R0), Imm(CStateRegion::TlbMapEntries));
    Op1(SLJIT_MOV_P, Host(SLJIT_R0), { SLJIT_MEM2(Base, SLJIT_R0), SLJIT_POINTER_SHIFT });
    sljit_jump * Unmapped = Compare(SLJIT_EQUAL, Host(SLJIT_R0), Imm(-1));
    Op2(SLJIT_ADD, Host(HostReg), Host(SLJIT_R0), Host(SLJIT_R1));
    sljit_jump * Mapped = Jump(SLJIT_JUMP);
    SetHere(Unmapped);
    Op1(SLJIT_MOV, Host(HostReg), Imm((sljit_sw)(g_MMU->Rdram() + UnusedPhysicalAddress)));
    SetHere(Mapped);
}

void CSljitRecompilerOps::StoreDirty(const CRegInfo & RegSet)
{
    for (Bank Type : Banks)
    {
        for (size_t Slot = 0; Slot < SlotCount[Type]; Slot++)
        {
            if (RegSet.m_Slots[Type][Slot].Dirty)
            {
                StoreSlot(RegSet, Type, Slot);
            }
        }
    }
}

void CSljitRecompilerOps::WriteBack(CRegInfo & RegSet)
{
    StoreDirty(RegSet);
    for (Bank Type : Banks)
    {
        for (CRegInfo::SLOT & Slot : RegSet.m_Slots[Type])
        {
            Slot.Dirty = false;
        }
    }
}

/*
 * After a call of C++ code that wrote WrittenReg in memory. It can have written
 * any floating point register, and no host register for these survives anyway.
 */
void CSljitRecompilerOps::DropClobbered(uint32_t WrittenReg)
{
    DropStackPointer();
    for (size_t Slot = 0; Slot < SlotCount[CRegInfo::Gpr]; Slot++)
    {
        CRegInfo::SLOT & Entry = m_RegWorkingSet.m_Slots[CRegInfo::Gpr][Slot];
        if (Slot >= SavedSlots || Entry.Reg == WrittenReg)
        {
            Entry = CRegInfo::SLOT();
        }
    }
    for (CRegInfo::SLOT & Entry : m_RegWorkingSet.m_Slots[CRegInfo::Fpr])
    {
        Entry = CRegInfo::SLOT();
    }
}

void CSljitRecompilerOps::ReloadClobbered(const CRegInfo & RegSet, uint32_t WrittenReg)
{
    for (Bank Type : Banks)
    {
        for (size_t Slot = 0; Slot < SlotCount[Type]; Slot++)
        {
            const uint32_t Reg = RegSet.m_Slots[Type][Slot].Reg;
            if (Reg != 0 && (Type == CRegInfo::Fpr || Slot >= SavedSlots || Reg == WrittenReg))
            {
                LoadSlot(RegSet, Type, Slot);
            }
        }
    }
}

bool CSljitRecompilerOps::CanLinkDirectly(const CRegInfo & From, const CRegInfo & To)
{
    if (To.GetFpuBeenUsed() && !From.GetFpuBeenUsed())
    {
        return false;
    }
    for (Bank Type : Banks)
    {
        for (size_t Slot = 0; Slot < SlotCount[Type]; Slot++)
        {
            const CRegInfo::SLOT & Source = From.m_Slots[Type][Slot], & Target = To.m_Slots[Type][Slot];
            if (Target.Reg != 0 ? Source.Reg != Target.Reg || (Source.Dirty && !Target.Dirty) : Source.Dirty)
            {
                return false;
            }
        }
    }
    return true;
}

// Changes the working set to what the code at TargetPC expects
void CSljitRecompilerOps::SyncWorkingSet(const CRegInfo & To, uint32_t TargetPC)
{
    CRegInfo & From = m_RegWorkingSet;
    for (Bank Type : Banks)
    {
        for (size_t Slot = 0; Slot < SlotCount[Type]; Slot++)
        {
            CRegInfo::SLOT & Entry = From.m_Slots[Type][Slot];
            const size_t Target = Entry.Reg != 0 ? To.Find(Type, Entry.Reg) : CRegInfo::NoSlot;
            if (Entry.Dirty && (Target == CRegInfo::NoSlot || !To.m_Slots[Type][Target].Dirty))
            {
                StoreSlot(From, Type, Slot);
                Entry.Dirty = false;
            }
            if (Target == CRegInfo::NoSlot)
            {
                Entry = CRegInfo::SLOT();
            }
        }
    }

    if (To.GetFpuBeenUsed() && !From.GetFpuBeenUsed())
    {
        // Entering the block again at this address repeats the test
        Operand Status = State(&g_Reg->STATUS_REGISTER);
        sljit_emit_op2u(m_Compiler, SLJIT_AND32 | SLJIT_SET_Z, Status.Reg, Status.Value, SLJIT_IMM, STATUS_CU1);
        sljit_jump * Usable = Jump(SLJIT_NOT_ZERO);
        StoreDirty(From);
        EmitExit(TargetPC);
        SetHere(Usable);
        From.SetFpuBeenUsed(true);
    }

    for (Bank Type : Banks)
    {
        for (bool Moving = true; Moving;)
        {
            Moving = false;
            size_t Blocked = CRegInfo::NoSlot;
            for (size_t Slot = 0; Slot < SlotCount[Type]; Slot++)
            {
                const uint32_t Reg = To.m_Slots[Type][Slot].Reg;
                const size_t Source = Reg != 0 ? From.Find(Type, Reg) : CRegInfo::NoSlot;
                if (Source == CRegInfo::NoSlot || Source == Slot)
                {
                    continue;
                }
                if (From.m_Slots[Type][Slot].Reg != 0)
                {
                    Blocked = Slot;
                    continue;
                }
                MoveSlot(Type, Slot, Source);
                Moving = true;
            }
            if (!Moving && Blocked != CRegInfo::NoSlot)
            {
                // A cycle, send one of the registers through memory
                StoreSlot(From, Type, Blocked);
                From.m_Slots[Type][Blocked] = CRegInfo::SLOT();
                Moving = true;
            }
        }

        for (size_t Slot = 0; Slot < SlotCount[Type]; Slot++)
        {
            const uint32_t Reg = To.m_Slots[Type][Slot].Reg;
            if (Reg != 0 && From.m_Slots[Type][Slot].Reg == 0 && !(Type == CRegInfo::Gpr && Reg == CRegInfo::StackPointer))
            {
                LoadSlot(To, Type, Slot);
            }
        }
    }
    if (To.Find(CRegInfo::Gpr, CRegInfo::StackPointer) != CRegInfo::NoSlot && From.Find(CRegInfo::Gpr, CRegInfo::StackPointer) == CRegInfo::NoSlot)
    {
        const size_t Register = To.Find(CRegInfo::Gpr, 29);
        EmitStackPointer(HostReg(CRegInfo::Gpr, To.Find(CRegInfo::Gpr, CRegInfo::StackPointer)),
            Register != CRegInfo::NoSlot ? Host(HostReg(CRegInfo::Gpr, Register)) : State(&g_Reg->m_GPR[29]));
    }
    const uint32_t Cycles = From.GetBlockCycleCount();
    From = To;
    From.SetBlockCycleCount(Cycles);
}

// Picks what to keep in host registers over the code from the current section to LastPC
CRegInfo CSljitRecompilerOps::LoopRegisters(const CRegInfo & Enter, uint32_t LastPC) const
{
    const uint32_t FirstPC = m_Section->m_EnterPC;
    uint32_t Uses[CRegInfo::BankCount][65] = {};
    bool Written[CRegInfo::BankCount][65] = {};
    for (uint32_t PC = FirstPC; PC <= LastPC && (PC & ~0xFFF) == (FirstPC & ~0xFFF); PC += 4)
    {
        OPCODE Opcode;
        if (!LoadOpcode(PC, Opcode))
        {
            break;
        }
        const uint32_t Read = ReadRegisters(Opcode), Write = WrittenRegister(Opcode);
        for (uint32_t Reg = 0; Reg < 32; Reg++)
        {
            Uses[CRegInfo::Gpr][Reg] += (Read >> Reg) & 1;
        }
        Uses[CRegInfo::Gpr][Write] += 1;
        Uses[CRegInfo::Gpr][CRegInfo::StackPointer] += UsesStackPointer(Opcode) ? 1 : 0;
        Written[CRegInfo::Gpr][Write] = true;

        const FloatOperands Float = FloatRegisters(Opcode);
        Uses[CRegInfo::Fpr][Float.Read[0]] += 1;
        Uses[CRegInfo::Fpr][Float.Read[1]] += 1;
        Uses[CRegInfo::Fpr][Float.Written] += 1;
        Written[CRegInfo::Fpr][Float.Written] = true;
    }

    CRegInfo Result;
    Result.SetFpuBeenUsed(Enter.GetFpuBeenUsed());
    for (Bank Type : Banks)
    {
        std::vector<uint32_t> Regs;
        for (uint32_t Reg = 1; Reg < 65; Reg++)
        {
            if (Uses[Type][Reg] != 0)
            {
                Regs.push_back(Reg);
            }
        }
        std::stable_sort(Regs.begin(), Regs.end(), [&](uint32_t Left, uint32_t Right) { return Uses[Type][Left] > Uses[Type][Right]; });
        for (size_t i = 0; Type == CRegInfo::Fpr && i < Regs.size(); i++)
        {
            const uint32_t Kept = Regs[i];
            Regs.erase(std::remove_if(Regs.begin() + i + 1, Regs.end(), [=](uint32_t Reg) { return CRegInfo::FprConflict(Kept, Reg); }), Regs.end());
        }
        if (Regs.size() > SlotCount[Type])
        {
            // Leave some for the others, or they would push out the registers kept here
            Regs.resize(SlotCount[Type] - 2);
        }

        auto Place = [&](uint32_t Reg, size_t Slot)
        {
            const size_t Current = Enter.Find(Type, Reg);
            CRegInfo::SLOT & Entry = Result.m_Slots[Type][Slot];
            Entry.Reg = (uint8_t)Reg;
            Entry.Dirty = Written[Type][Reg] || (Current != CRegInfo::NoSlot && Enter.m_Slots[Type][Current].Dirty);
            Result.Touch(Type, Slot);
        };
        for (uint32_t Reg : Regs)
        {
            const size_t Current = Enter.Find(Type, Reg);
            if (Current != CRegInfo::NoSlot)
            {
                Place(Reg, Current);
            }
        }
        for (uint32_t Reg : Regs)
        {
            for (size_t Slot = 0; Slot < SlotCount[Type] && Result.Find(Type, Reg) == CRegInfo::NoSlot; Slot++)
            {
                if (Result.m_Slots[Type][Slot].Reg == 0)
                {
                    Place(Reg, Slot);
                }
            }
        }
    }
    return Result;
}

// Floating point registers

CSljitRecompilerOps::Operand CSljitRecompilerOps::FprMemory(uint32_t Reg, bool Double, sljit_s32 Temp)
{
    Op1(SLJIT_MOV_P, Host(Temp), Double ? State(&g_Reg->m_FPR_D[Reg]) : State(&g_Reg->m_FPR_S[Reg]));
    return { SLJIT_MEM1(Temp), 0 };
}

CSljitRecompilerOps::Operand CSljitRecompilerOps::FprSrc(uint32_t Reg, bool Double, sljit_s32 Temp)
{
    if (!m_CacheRegisters)
    {
        return FprMemory(Reg, Double, Temp);
    }
    const uint32_t Id = CRegInfo::FprId(Reg, Double);
    size_t Slot = m_RegWorkingSet.Find(CRegInfo::Fpr, Id);
    if (Slot == CRegInfo::NoSlot)
    {
        Slot = Allocate(CRegInfo::Fpr, Id);
        LoadSlot(m_RegWorkingSet, CRegInfo::Fpr, Slot);
    }
    m_RegWorkingSet.Touch(CRegInfo::Fpr, Slot);
    return Host(HostReg(CRegInfo::Fpr, Slot));
}

void CSljitRecompilerOps::FprSources(Operand & Source1, Operand & Source2, bool Double)
{
    Source1 = FprSrc(m_Opcode.fs, Double, SLJIT_R1);
    if (m_CacheRegisters && CRegInfo::FprConflict(CRegInfo::FprId(m_Opcode.fs, Double), CRegInfo::FprId(m_Opcode.ft, Double)))
    {
        // The second one takes the place of the first
        Fop1(SLJIT_MOV_F64, Host(SLJIT_FR0), Source1);
        Source1 = Host(SLJIT_FR0);
    }
    Source2 = FprSrc(m_Opcode.ft, Double, SLJIT_R2);
}

/*
 * Like Dest(). This can be the host register of a source that conflicts with
 * the result, so the sources must not be used after the first write to it.
 */
sljit_s32 CSljitRecompilerOps::FprDest(uint32_t Reg, bool Double)
{
    if (!m_CacheRegisters)
    {
        return SLJIT_FR0;
    }
    const uint32_t Id = CRegInfo::FprId(Reg, Double);
    size_t Slot = m_RegWorkingSet.Find(CRegInfo::Fpr, Id);
    if (Slot == CRegInfo::NoSlot)
    {
        Slot = Allocate(CRegInfo::Fpr, Id);
    }
    m_RegWorkingSet.Touch(CRegInfo::Fpr, Slot);
    return HostReg(CRegInfo::Fpr, Slot);
}

void CSljitRecompilerOps::FprCommit(uint32_t Reg, bool Double, sljit_s32 HostReg)
{
    if (m_CacheRegisters)
    {
        m_RegWorkingSet.m_Slots[CRegInfo::Fpr][m_RegWorkingSet.Find(CRegInfo::Fpr, CRegInfo::FprId(Reg, Double))].Dirty = true;
        return;
    }
    Fop1(Double ? SLJIT_MOV_F64 : SLJIT_MOV_F32, FprMemory(Reg, Double, SLJIT_R1), Host(HostReg));
}

void CSljitRecompilerOps::FprToHost(sljit_s32 HostReg, uint32_t Reg, bool Double)
{
    Operand Source = FprSrc(Reg, Double);
    if (m_CacheRegisters)
    {
        sljit_emit_fcopy(m_Compiler, Double ? SLJIT_COPY_FROM_F64 : SLJIT_COPY32_FROM_F32, Source.Reg, HostReg);
        return;
    }
    Op1(Double ? SLJIT_MOV : SLJIT_MOV32, Host(HostReg), Source);
}

void CSljitRecompilerOps::HostToFpr(uint32_t Reg, bool Double, sljit_s32 HostReg)
{
    if (m_CacheRegisters)
    {
        sljit_emit_fcopy(m_Compiler, Double ? SLJIT_COPY_TO_F64 : SLJIT_COPY32_TO_F32, FprDest(Reg, Double), HostReg);
        FprCommit(Reg, Double, SLJIT_FR0);
        return;
    }
    Op1(Double ? SLJIT_MOV : SLJIT_MOV32, FprMemory(Reg, Double, SLJIT_R1), Host(HostReg));
}

// Host opcodes

void CSljitRecompilerOps::Op1(sljit_s32 Op, Operand Dst, Operand Source)
{
    sljit_emit_op1(m_Compiler, Op, Dst.Reg, Dst.Value, Source.Reg, Source.Value);
}

void CSljitRecompilerOps::Op2(sljit_s32 Op, Operand Dst, Operand Source1, Operand Source2)
{
    sljit_emit_op2(m_Compiler, Op, Dst.Reg, Dst.Value, Source1.Reg, Source1.Value, Source2.Reg, Source2.Value);
}

void CSljitRecompilerOps::Fop1(sljit_s32 Op, Operand Dst, Operand Source)
{
    sljit_emit_fop1(m_Compiler, Op, Dst.Reg, Dst.Value, Source.Reg, Source.Value);
}

void CSljitRecompilerOps::Fop2(sljit_s32 Op, Operand Dst, Operand Source1, Operand Source2)
{
    sljit_emit_fop2(m_Compiler, Op, Dst.Reg, Dst.Value, Source1.Reg, Source1.Value, Source2.Reg, Source2.Value);
}

void CSljitRecompilerOps::Call(sljit_s32 ArgTypes, sljit_sw Function)
{
    sljit_emit_icall(m_Compiler, SLJIT_CALL, ArgTypes, SLJIT_IMM, Function);
}

sljit_jump * CSljitRecompilerOps::Jump(sljit_s32 Type)
{
    return sljit_emit_jump(m_Compiler, Type);
}

sljit_jump * CSljitRecompilerOps::Compare(sljit_s32 Type, Operand Source1, Operand Source2)
{
    return sljit_emit_cmp(m_Compiler, Type, Source1.Reg, Source1.Value, Source2.Reg, Source2.Value);
}

void CSljitRecompilerOps::SetHere(sljit_jump * Jump)
{
    sljit_set_label(Jump, sljit_emit_label(m_Compiler));
}

// Block entry and exit

void CSljitRecompilerOps::EmitEnter(sljit_compiler * Compiler)
{
    sljit_emit_enter(Compiler, 0, SLJIT_ARGS1V(P), ScratchCount | SLJIT_ENTER_FLOAT(FloatCount), SavedCount, LocalBytes);
}

void CSljitRecompilerOps::EnterCodeBlock()
{
    m_Compiler = sljit_create_compiler(nullptr);
    if (m_Compiler == nullptr)
    {
        g_Notify->FatalError(MSG_MEM_ALLOC_ERROR);
        return;
    }
    m_CacheRegisters = g_System->bRegCaching();
#ifdef LUNA_JIT_COMPARE
    m_CacheRegisters = m_CacheRegisters && CompareLog::RegisterCache();
#endif
    EmitEnter(m_Compiler);
}

void CSljitRecompilerOps::ExitCodeBlock()
{
    m_ExitJumps.push_back(Jump(SLJIT_JUMP));
}

void CSljitRecompilerOps::ReturnIfSet()
{
    m_ExitJumps.push_back(Compare(SLJIT_NOT_EQUAL, Host(SLJIT_RETURN_REG), Imm(0)));
}

void CSljitRecompilerOps::CompileExitCode()
{
    for (size_t i = 0; i < m_ColdPaths.size(); i++)
    {
        m_ColdPaths[i]();
    }
    sljit_label * Exit = sljit_emit_label(m_Compiler);
    for (sljit_jump * ExitJump : m_ExitJumps)
    {
        sljit_set_label(ExitJump, Exit);
    }
    sljit_emit_return_void(m_Compiler);

    uint8_t * & RecompPos = *g_RecompPos;
    sljit_generate_code_buffer Buffer = { RecompPos, CRecompMemory::MaxBlockSize, 0 };
    uint8_t * Entry = (uint8_t *)sljit_generate_code(m_Compiler, SLJIT_GENERATE_CODE_BUFFER, &Buffer);
    if (Entry != RecompPos)
    {
        WriteTrace(TraceRecompiler, TraceError, "SLJIT error %d", sljit_get_compiler_error(m_Compiler));
        g_Notify->FatalError("Failed to generate code");
        return;
    }

    uint8_t * End = Entry + ((sljit_get_generated_code_size(m_Compiler) + 15) & ~(size_t)15);
    RecompPos = End;

    sljit_free_compiler(m_Compiler);
    m_Compiler = nullptr;
}

void CSljitRecompilerOps::EmitExit(uint32_t PC)
{
    if (PC != NoPC)
    {
        Op1(SLJIT_MOV32, State(&g_Reg->m_PROGRAM_COUNTER), Imm((int32_t)PC));
    }
    ExitCodeBlock();
}

void CSljitRecompilerOps::CompileExit(uint32_t /*JumpPC*/, uint32_t TargetPC, CRegInfo & ExitRegSet, CExitInfo::EXIT_REASON /*reason*/)
{
    FlushCycles(ExitRegSet);
    WriteBack(ExitRegSet);
    EmitExit(TargetPC);
}

// Timers

uint32_t CSljitRecompilerOps::PendingCycles() const
{
    return m_RegWorkingSet.GetBlockCycleCount() - g_System->CountPerOp();
}

void CSljitRecompilerOps::FlushCycles(CRegInfo & RegSet)
{
    if (RegSet.GetBlockCycleCount() != 0)
    {
        Op2(SLJIT_SUB32, State(g_NextTimer), State(g_NextTimer), Imm(RegSet.GetBlockCycleCount()));
        RegSet.SetBlockCycleCount(0);
    }
}

void CSljitRecompilerOps::EmitTimerCheck(uint32_t TargetPC)
{
    sljit_jump * TimerDone = Compare(SLJIT_SIG_LESS | SLJIT_32, State(g_NextTimer), Imm(0));
    sljit_jump * EventQueued = Compare(SLJIT_NOT_EQUAL | SLJIT_32, State(&g_SystemEvents->DoSomething()), Imm(0));
    sljit_label * Continue = sljit_emit_label(m_Compiler);
    const CRegInfo RegSet = m_RegWorkingSet;

    m_ColdPaths.push_back([=]()
    {
        sljit_label * ColdPath = sljit_emit_label(m_Compiler);
        sljit_set_label(TimerDone, ColdPath);
        sljit_set_label(EventQueued, ColdPath);
        StoreDirty(RegSet);
        if (TargetPC != NoPC)
        {
            Op1(SLJIT_MOV32, State(&g_Reg->m_PROGRAM_COUNTER), Imm((int32_t)TargetPC));
        }
        Call(SLJIT_ARGS0(W), SLJIT_FUNC_ADDR(SljitHelpers::CheckTimers));
        ReturnIfSet();
        ReloadClobbered(RegSet, 0);
        sljit_set_label(Jump(SLJIT_JUMP), Continue);
    });
}

void CSljitRecompilerOps::EmitPermLoop(uint32_t PC)
{
    StoreDirty(m_RegWorkingSet);
    Op1(SLJIT_MOV32, State(&g_Reg->m_PROGRAM_COUNTER), Imm((int32_t)PC));
    Call(SLJIT_ARGS0V(), SLJIT_FUNC_ADDR(SljitHelpers::PermLoop));
    ExitCodeBlock();
}

/*
 * The branch code checks the timers itself before it hands a jump over, so
 * that the check is done exactly where the interpreter does it. What is left
 * for the calls of CCodeSection are the cycles.
 */
void CSljitRecompilerOps::UpdateCounters(CRegInfo & RegSet, bool /*CheckTimer*/, bool /*ClearValues*/)
{
    FlushCycles(RegSet);
}

void CSljitRecompilerOps::CompileSystemCheck(uint32_t /*TargetPC*/, const CRegInfo & /*RegSet*/)
{
}

void CSljitRecompilerOps::CompileInPermLoop(CRegInfo & /*RegSet*/, uint32_t /*ProgramCounter*/)
{
}

// Interpreter

bool CSljitRecompilerOps::InDelaySlot() const
{
    return m_NextInstruction == DELAY_SLOT || m_NextInstruction == JUMP;
}

uint32_t CSljitRecompilerOps::DelaySlotFlags() const
{
    return InDelaySlot() ? SljitHelpers::InDelaySlot | (m_JumpTestsTimer ? SljitHelpers::TestTimer : 0) : 0;
}

void CSljitRecompilerOps::CallInterpreter(OPCODE Opcode, uint32_t PC, uint32_t Cycles, uint32_t Flags)
{
    Op1(SLJIT_MOV32, Host(SLJIT_R0), Imm((int32_t)Opcode.Hex));
    Op1(SLJIT_MOV32, Host(SLJIT_R1), Imm((int32_t)PC));
    Op1(SLJIT_MOV32, Host(SLJIT_R2), Imm((int32_t)Cycles));
    Op1(SLJIT_MOV32, Host(SLJIT_R3), Imm((int32_t)Flags));
    Call(SLJIT_ARGS4(W, 32, 32, 32, 32), SLJIT_FUNC_ADDR(SljitHelpers::InterpretOpcode));
    ReturnIfSet();
}

void CSljitRecompilerOps::Interpret(uint32_t Flags)
{
    WriteBack(m_RegWorkingSet);
    CallInterpreter(m_Opcode, m_CompilePC, PendingCycles(), Flags | DelaySlotFlags());
    DropClobbered(WrittenRegister(m_Opcode));
}

void CSljitRecompilerOps::InterpretExactTimer()
{
    Interpret(SljitHelpers::ExactTimer);
}

void CSljitRecompilerOps::UnknownOpcode()
{
    InterpretExactTimer();
    if (m_NextInstruction == NORMAL)
    {
        CompileExit(m_CompilePC, m_CompilePC + 4, m_RegWorkingSet, CExitInfo::Normal);
        m_NextInstruction = END_BLOCK;
    }
}

void CSljitRecompilerOps::CompileExecuteBP()
{
    CompileExit(m_CompilePC, m_CompilePC, m_RegWorkingSet, CExitInfo::Normal);
    SetHere(m_ExitJumps.back());
    m_ExitJumps.pop_back();
    Call(SLJIT_ARGS0V(), SLJIT_FUNC_ADDR(SljitHelpers::BreakPoint));
    ExitCodeBlock();
    m_NextInstruction = END_BLOCK;
}

void CSljitRecompilerOps::CompileExecuteDelaySlotBP()
{
    CompileExit(m_CompilePC, m_CompilePC, m_RegWorkingSet, CExitInfo::Normal);
    SetHere(m_ExitJumps.back());
    m_ExitJumps.pop_back();
    Call(SLJIT_ARGS0V(), SLJIT_FUNC_ADDR(SljitHelpers::BreakPointDelaySlot));
    ExitCodeBlock();
    m_NextInstruction = END_BLOCK;
}

// Sections

bool CSljitRecompilerOps::InheritParentInfo()
{
    struct LINK
    {
        CJumpInfo * JumpInfo;
        sljit_jump * Jump;
    };

    // The code of a parent that falls through ends right here, so it comes first
    std::vector<LINK> Links;
    bool FallThrough = false;
    uint32_t LoopEndPC = 0;
    for (CCodeSection * Parent : m_Section->m_ParentSection)
    {
        if (Parent->m_CompiledLocation == nullptr)
        {
            // It ends with a jump to this section, include the delay slot
            LoopEndPC = std::max(LoopEndPC, Parent->m_EndPC + 4);
            continue;
        }
        CJumpInfo * JumpInfos[] = { &Parent->m_Cont, &Parent->m_Jump };
        CCodeSection * Targets[] = { Parent->m_ContinueSection, Parent->m_JumpSection };
        for (int i = 0; i < 2; i++)
        {
            CJumpInfo & JumpInfo = *JumpInfos[i];
            if (Targets[i] != m_Section)
            {
                continue;
            }
            if (JumpInfo.FallThrough)
            {
                FlushCycles(JumpInfo.RegSet);
                JumpInfo.FallThrough = false;
                FallThrough = true;
                Links.insert(Links.begin(), { &JumpInfo, nullptr });
            }
            if (JumpInfo.LinkLocation != nullptr)
            {
                Links.push_back({ &JumpInfo, (sljit_jump *)JumpInfo.LinkLocation });
                JumpInfo.LinkLocation = nullptr;
            }
        }
    }

    CRegInfo Enter;
    if (!Links.empty())
    {
        Enter = Links[0].JumpInfo->RegSet;
        if (LoopEndPC != 0)
        {
            Enter = m_CacheRegisters ? LoopRegisters(Enter, LoopEndPC) : CRegInfo();
        }
        for (const LINK & Link : Links)
        {
            const CRegInfo & RegSet = Link.JumpInfo->RegSet;
            if (LoopEndPC != 0)
            {
                break;
            }
            for (Bank Type : Banks)
            {
                for (CRegInfo::SLOT & Slot : Enter.m_Slots[Type])
                {
                    const size_t Other = Slot.Reg != 0 ? RegSet.Find(Type, Slot.Reg) : CRegInfo::NoSlot;
                    if (Other == CRegInfo::NoSlot)
                    {
                        Slot = CRegInfo::SLOT();
                    }
                    else if (RegSet.m_Slots[Type][Other].Dirty)
                    {
                        Slot.Dirty = true;
                    }
                }
            }
            if (!RegSet.GetFpuBeenUsed())
            {
                Enter.SetFpuBeenUsed(false);
            }
        }
    }

    std::vector<sljit_jump *> ToLabel;
    bool Reachable = FallThrough;
    for (const LINK & Link : Links)
    {
        if (Link.Jump != nullptr)
        {
            if (CanLinkDirectly(Link.JumpInfo->RegSet, Enter))
            {
                ToLabel.push_back(Link.Jump);
                continue;
            }
            if (Reachable)
            {
                ToLabel.push_back(Jump(SLJIT_JUMP));
            }
            SetHere(Link.Jump);
        }
        SetRegWorkingSet(Link.JumpInfo->RegSet);
        SyncWorkingSet(Enter, m_Section->m_EnterPC);
        Reachable = true;
    }

    sljit_label * Label = sljit_emit_label(m_Compiler);
    for (sljit_jump * Link : ToLabel)
    {
        sljit_set_label(Link, Label);
    }
    m_SectionLabels[m_Section] = Label;
    Enter.SetBlockCycleCount(0);
    m_Section->m_RegEnter = Enter;
    SetRegWorkingSet(Enter);
    return true;
}

void CSljitRecompilerOps::LinkJump(CJumpInfo & JumpInfo, uint32_t /*SectionID*/, uint32_t /*FromSectionID*/)
{
    if (JumpInfo.LinkLocation != nullptr)
    {
        SetHere((sljit_jump *)JumpInfo.LinkLocation);
        JumpInfo.LinkLocation = nullptr;
    }
}

void CSljitRecompilerOps::JumpToSection(CCodeSection * Section)
{
    SyncWorkingSet(Section->m_RegEnter, Section->m_EnterPC);
    sljit_set_label(Jump(SLJIT_JUMP), m_SectionLabels.at(Section));
}

void CSljitRecompilerOps::JumpToUnknown(CJumpInfo * JumpInfo)
{
    FlushCycles(JumpInfo->RegSet);
    JumpInfo->LinkLocation = (uint32_t *)Jump(SLJIT_JUMP);
}

// CCodeSection calls it right before JumpToSection(), which knows the address
void CSljitRecompilerOps::SyncRegState(const CRegInfo & /*SyncTo*/)
{
}

CRegInfo & CSljitRecompilerOps::GetRegWorkingSet()
{
    return m_RegWorkingSet;
}

void CSljitRecompilerOps::SetRegWorkingSet(const CRegInfo & RegInfo)
{
    m_RegWorkingSet = RegInfo;
}

void CSljitRecompilerOps::SetCurrentPC(uint32_t ProgramCounter)
{
    m_CompilePC = ProgramCounter;
    __except_try()
    {
        if (!LoadOpcode(m_CompilePC, m_Opcode))
        {
            g_Notify->FatalError(GS(MSG_FAIL_LOAD_WORD));
        }
    }
    __except_catch()
    {
        g_Notify->FatalError(GS(MSG_UNKNOWN_MEM_ACTION));
    }
    __except_endtry()
}

uint32_t CSljitRecompilerOps::GetCurrentPC()
{
    return m_CompilePC;
}

void CSljitRecompilerOps::SetCurrentSection(CCodeSection * section)
{
    m_Section = section;
}

void CSljitRecompilerOps::SetNextStepType(STEP_TYPE StepType)
{
    m_NextInstruction = StepType;
}

STEP_TYPE CSljitRecompilerOps::GetNextStepType()
{
    return m_NextInstruction;
}

const OPCODE & CSljitRecompilerOps::GetOpcode() const
{
    return m_Opcode;
}

void CSljitRecompilerOps::PreCompileOpcode()
{
    if (!g_System->CounterFactorZero() || m_RegWorkingSet.GetBlockCycleCount() == 0)
    {
        m_RegWorkingSet.SetBlockCycleCount(m_RegWorkingSet.GetBlockCycleCount() + g_System->CountPerOp());
    }
}

void CSljitRecompilerOps::PostCompileOpcode()
{
    if (!m_Section->m_DelaySlot)
    {
        return;
    }

    // Delay slot of a likely branch, the branch itself is in the parent
    FlushCycles(m_RegWorkingSet);
    const uint32_t BranchPC = m_Section->m_Jump.JumpPC;
    OPCODE Branch;
    if (BranchPC != NoPC && LoadOpcode(BranchPC, Branch))
    {
        if (IsPermLoop(BranchPC, Branch))
        {
            EmitPermLoop(BranchPC);
        }
        else if (m_Section->m_Jump.TargetPC <= BranchPC)
        {
            EmitTimerCheck(m_Section->m_Jump.TargetPC);
        }
    }
}

// Jumps and branches

bool CSljitRecompilerOps::IsPermLoop(uint32_t PC, OPCODE Opcode)
{
    switch (Opcode.op)
    {
    case R4300i_J:
    case R4300i_JAL:
        return (PC & 0xF0000000) + (Opcode.target << 2) == PC;
    case R4300i_BEQ:
    case R4300i_BNE:
    case R4300i_BLEZ:
    case R4300i_BGTZ:
    case R4300i_BEQL:
    case R4300i_BNEL:
    case R4300i_BLEZL:
    case R4300i_BGTZL:
        return RelativeTarget(PC, Opcode) == PC && !DelaySlotEffectsCompare(PC, Opcode.rs, Opcode.rt);
    }
    return false;
}

// The interpreter skips to the next timer before the delay slot for these
bool CSljitRecompilerOps::IsPermLoopAtBranch(uint32_t PC, OPCODE Opcode)
{
    return Opcode.op == R4300i_REGIMM && RelativeTarget(PC, Opcode) == PC && !DelaySlotEffectsCompare(PC, Opcode.rs, 0);
}

CSljitRecompilerOps::Known CSljitRecompilerOps::KnownResult(BRANCH_COMPARE CompareType, OPCODE Opcode)
{
    switch (CompareType)
    {
    case CompareTypeBEQ: return Opcode.rs == Opcode.rt ? Known::Taken : Known::No;
    case CompareTypeBNE: return Opcode.rs == Opcode.rt ? Known::NotTaken : Known::No;
    case CompareTypeBLEZ:
    case CompareTypeBGEZ: return Opcode.rs == 0 ? Known::Taken : Known::No;
    case CompareTypeBLTZ:
    case CompareTypeBGTZ: return Opcode.rs == 0 ? Known::NotTaken : Known::No;
    default: return Known::No;
    }
}

// Sets the host flags, returns the condition for a taken branch
sljit_s32 CSljitRecompilerOps::EmitCondition(BRANCH_COMPARE CompareType)
{
    auto Test = [&](sljit_s32 Flags, Operand Source1, Operand Source2)
    {
        sljit_emit_op2u(m_Compiler, SLJIT_SUB | Flags, Source1.Reg, Source1.Value, Source2.Reg, Source2.Value);
    };

    switch (CompareType)
    {
    case CompareTypeBEQ:
        Test(SLJIT_SET_Z, Src(m_Opcode.rs), Src(m_Opcode.rt));
        return SLJIT_EQUAL;
    case CompareTypeBNE:
        Test(SLJIT_SET_Z, Src(m_Opcode.rs), Src(m_Opcode.rt));
        return SLJIT_NOT_EQUAL;
    case CompareTypeBLTZ:
        Test(SLJIT_SET_SIG_LESS, Src(m_Opcode.rs), Imm(0));
        return SLJIT_SIG_LESS;
    case CompareTypeBGEZ:
        Test(SLJIT_SET_SIG_GREATER_EQUAL, Src(m_Opcode.rs), Imm(0));
        return SLJIT_SIG_GREATER_EQUAL;
    case CompareTypeBLEZ:
        Test(SLJIT_SET_SIG_LESS_EQUAL, Src(m_Opcode.rs), Imm(0));
        return SLJIT_SIG_LESS_EQUAL;
    case CompareTypeBGTZ:
        Test(SLJIT_SET_SIG_GREATER, Src(m_Opcode.rs), Imm(0));
        return SLJIT_SIG_GREATER;
    case CompareTypeCOP1BCF:
    case CompareTypeCOP1BCT:
        {
            Operand Control = State(&g_Reg->m_FPCR[31]);
            sljit_emit_op2u(m_Compiler, SLJIT_AND32 | SLJIT_SET_Z, Control.Reg, Control.Value, SLJIT_IMM, FPCSR_C);
            return CompareType == CompareTypeCOP1BCT ? SLJIT_NOT_ZERO : SLJIT_ZERO;
        }
    }
    return SLJIT_EQUAL;
}

uint32_t CSljitRecompilerOps::BranchTarget() const
{
    if (m_Opcode.op == R4300i_J || m_Opcode.op == R4300i_JAL)
    {
        return (m_CompilePC & 0xF0000000) + (m_Opcode.target << 2);
    }
    return RelativeTarget(m_CompilePC, m_Opcode);
}

void CSljitRecompilerOps::EmitLink(uint32_t Reg)
{
    if (Reg != 0)
    {
        sljit_s32 Dst = Dest(Reg);
        Op1(SLJIT_MOV, Host(Dst), Imm((int32_t)(m_CompilePC + 8)));
        Commit(Reg, Dst);
    }
}

// The delay slot is in the next page, which can be mapped to other code later. Expects the target in SLJIT_R2
void CSljitRecompilerOps::EmitOverflow(uint32_t Flags)
{
    StoreDirty(m_RegWorkingSet);
    Op1(SLJIT_MOV32, Host(SLJIT_R0), Imm((int32_t)m_CompilePC));
    Op1(SLJIT_MOV32, Host(SLJIT_R1), Imm((int32_t)m_RegWorkingSet.GetBlockCycleCount()));
    Op1(SLJIT_MOV32, Host(SLJIT_R3), Imm((int32_t)Flags));
    Call(SLJIT_ARGS4V(32, 32, 32, 32), SLJIT_FUNC_ADDR(SljitHelpers::OverflowDelaySlot));
    ExitCodeBlock();
    m_NextInstruction = END_BLOCK;
}

void CSljitRecompilerOps::EmitTakenJump(uint32_t TargetPC, OPCODE Opcode)
{
    if (IsPermLoop(m_CompilePC, Opcode))
    {
        EmitPermLoop(m_CompilePC);
        m_Section->m_Jump.FallThrough = false;
        return;
    }
    if (TargetPC <= m_CompilePC)
    {
        EmitTimerCheck(TargetPC);
    }
    m_Section->m_Jump.FallThrough = true;
}

void CSljitRecompilerOps::FinishJump()
{
    m_Section->m_Cont.RegSet = m_RegWorkingSet;
    m_Section->m_Jump.RegSet = m_RegWorkingSet;
    m_Section->GenerateSectionLinkage();
    m_NextInstruction = END_BLOCK;
}

void CSljitRecompilerOps::Compile_Branch(BRANCH_COMPARE CompareType, BRANCH_TYPE BranchType, bool Link)
{
    const uint32_t TargetPC = BranchTarget();
    const uint32_t ContinuePC = m_CompilePC + 8;
    const Known Result = KnownResult(CompareType, m_Opcode);
    CJumpInfo & JumpInfo = m_Section->m_Jump;
    CJumpInfo & ContInfo = m_Section->m_Cont;

    if (m_NextInstruction == NORMAL)
    {
        if (BranchType == BranchTypeCop1)
        {
            CompileCop1Test();
        }
        if (TargetPC == ContinuePC)
        {
            if (Link)
            {
                EmitLink(31);
            }
            return;
        }

        const bool PermLoopAtBranch = IsPermLoopAtBranch(m_CompilePC, m_Opcode) && Result != Known::NotTaken;
        m_EarlyCondition = Result == Known::No && (AtPageEnd() || PermLoopAtBranch || (Link && m_Opcode.rs == 31) ||
            (BranchType == BranchTypeCop1 ? DelaySlotSetsCondition(m_CompilePC) :
                DelaySlotWrites(m_CompilePC, m_Opcode.rs, BranchType == BranchTypeRsRt ? m_Opcode.rt : 0)));

        if (m_EarlyCondition)
        {
            sljit_s32 Condition = EmitCondition(CompareType);
            sljit_emit_op_flags(m_Compiler, SLJIT_MOV, SLJIT_MEM1(SLJIT_SP), LocalCondition, Condition);
        }
        if (Link)
        {
            EmitLink(31);
        }
        if (AtPageEnd())
        {
            Op1(SLJIT_MOV32, Host(SLJIT_R2), Imm((int32_t)(Result == Known::NotTaken ? ContinuePC : TargetPC)));
            if (Result == Known::No)
            {
                sljit_jump * Taken = Compare(SLJIT_NOT_EQUAL, { SLJIT_MEM1(SLJIT_SP), LocalCondition }, Imm(0));
                Op1(SLJIT_MOV32, Host(SLJIT_R2), Imm((int32_t)ContinuePC));
                SetHere(Taken);
            }
            EmitOverflow(IsPermLoop(m_CompilePC, m_Opcode) ? SljitHelpers::OverflowPermLoop :
                IsPermLoopAtBranch(m_CompilePC, m_Opcode) ? SljitHelpers::OverflowPermLoopAtBranch : 0);
            return;
        }
        if (PermLoopAtBranch)
        {
            WriteBack(m_RegWorkingSet);
            DropClobbered(0);
            sljit_jump * NotTaken = nullptr;
            if (Result == Known::No)
            {
                NotTaken = Compare(SLJIT_EQUAL, { SLJIT_MEM1(SLJIT_SP), LocalCondition }, Imm(0));
            }
            Op1(SLJIT_MOV32, Host(SLJIT_R0), Imm((int32_t)PendingCycles()));
            Call(SLJIT_ARGS1V(32), SLJIT_FUNC_ADDR(SljitHelpers::PermLoopAtBranch));
            if (NotTaken != nullptr)
            {
                SetHere(NotTaken);
            }
        }
        m_NextInstruction = DO_DELAY_SLOT;
        return;
    }
    if (m_NextInstruction != DELAY_SLOT_DONE)
    {
        g_Notify->BreakPoint(__FILE__, __LINE__);
        return;
    }

    JumpInfo.JumpPC = m_CompilePC;
    JumpInfo.TargetPC = TargetPC;
    ContInfo.JumpPC = m_CompilePC;
    ContInfo.TargetPC = ContinuePC;
    JumpInfo.LinkLocation = JumpInfo.LinkLocation2 = nullptr;
    ContInfo.LinkLocation = ContInfo.LinkLocation2 = nullptr;
    JumpInfo.FallThrough = false;
    ContInfo.FallThrough = false;

    FlushCycles(m_RegWorkingSet);
    if (Result == Known::Taken)
    {
        EmitTakenJump(TargetPC, m_Opcode);
    }
    else if (Result == Known::NotTaken)
    {
        ContInfo.FallThrough = true;
    }
    else
    {
        auto JumpIf = [&](bool Taken)
        {
            if (m_EarlyCondition)
            {
                return Compare(Taken ? SLJIT_NOT_EQUAL : SLJIT_EQUAL, { SLJIT_MEM1(SLJIT_SP), LocalCondition }, Imm(0));
            }
            sljit_s32 Condition = EmitCondition(CompareType);
            return Jump(Taken ? Condition : Condition ^ 1);
        };

        if (TargetPC <= m_CompilePC)
        {
            ContInfo.LinkLocation = (uint32_t *)JumpIf(false);
            EmitTakenJump(TargetPC, m_Opcode);
        }
        else
        {
            JumpInfo.LinkLocation = (uint32_t *)JumpIf(true);
            ContInfo.FallThrough = true;
        }
    }
    FinishJump();
}

void CSljitRecompilerOps::Compile_BranchLikely(BRANCH_COMPARE CompareType, bool /*Link*/)
{
    const uint32_t TargetPC = BranchTarget();
    const Known Result = KnownResult(CompareType, m_Opcode);
    CJumpInfo & JumpInfo = m_Section->m_Jump;
    CJumpInfo & ContInfo = m_Section->m_Cont;

    if (m_NextInstruction == NORMAL)
    {
        if (CompareType == CompareTypeCOP1BCF || CompareType == CompareTypeCOP1BCT)
        {
            CompileCop1Test();
        }

        sljit_jump * NotTaken = nullptr;
        if (AtPageEnd())
        {
            if (Result == Known::No)
            {
                NotTaken = Jump(EmitCondition(CompareType) ^ 1);
            }
            if (Result != Known::NotTaken)
            {
                Op1(SLJIT_MOV32, Host(SLJIT_R2), Imm((int32_t)TargetPC));
                EmitOverflow(IsPermLoop(m_CompilePC, m_Opcode) ? SljitHelpers::OverflowPermLoop :
                    IsPermLoopAtBranch(m_CompilePC, m_Opcode) ? SljitHelpers::OverflowPermLoopAtBranch : 0);
            }
            if (NotTaken != nullptr)
            {
                SetHere(NotTaken);
            }
            if (Result != Known::Taken)
            {
                CompileExit(m_CompilePC, m_CompilePC + 8, m_RegWorkingSet, CExitInfo::Normal);
            }
            m_NextInstruction = END_BLOCK;
            return;
        }

        FlushCycles(m_RegWorkingSet);
        if (!g_System->bLinkBlocks())
        {
            JumpInfo.TargetPC = TargetPC;
        }
        JumpInfo.JumpPC = m_CompilePC;
        ContInfo.JumpPC = m_CompilePC;
        ContInfo.TargetPC = m_CompilePC + 8;
        JumpInfo.LinkLocation = JumpInfo.LinkLocation2 = nullptr;
        ContInfo.LinkLocation = ContInfo.LinkLocation2 = nullptr;
        JumpInfo.FallThrough = Result != Known::NotTaken;
        ContInfo.FallThrough = Result == Known::NotTaken;
        if (Result == Known::No)
        {
            ContInfo.LinkLocation = (uint32_t *)Jump(EmitCondition(CompareType) ^ 1);
        }
        if (Result != Known::NotTaken && IsPermLoopAtBranch(m_CompilePC, m_Opcode))
        {
            WriteBack(m_RegWorkingSet);
            DropClobbered(0);
            Op1(SLJIT_MOV32, Host(SLJIT_R0), Imm(-(int32_t)g_System->CountPerOp()));
            Call(SLJIT_ARGS1V(32), SLJIT_FUNC_ADDR(SljitHelpers::PermLoopAtBranch));
        }
        if (g_System->bLinkBlocks() || Result == Known::NotTaken)
        {
            FinishJump();
        }
        else
        {
            ContInfo.RegSet = m_RegWorkingSet;
            m_NextInstruction = DO_DELAY_SLOT;
        }
        return;
    }
    if (m_NextInstruction != DELAY_SLOT_DONE)
    {
        g_Notify->BreakPoint(__FILE__, __LINE__);
        return;
    }
    FlushCycles(m_RegWorkingSet);
    EmitTakenJump(TargetPC, m_Opcode);

    JumpInfo.RegSet = m_RegWorkingSet;
    m_Section->GenerateSectionLinkage();
    m_NextInstruction = END_BLOCK;
}

void CSljitRecompilerOps::J()
{
    if (m_NextInstruction == NORMAL)
    {
        if (m_Opcode.op == R4300i_JAL)
        {
            EmitLink(31);
        }
        if (AtPageEnd())
        {
            Op1(SLJIT_MOV32, Host(SLJIT_R2), Imm((int32_t)BranchTarget()));
            EmitOverflow(SljitHelpers::OverflowPermLoop);
            return;
        }
        m_NextInstruction = DO_DELAY_SLOT;
        return;
    }

    CJumpInfo & JumpInfo = m_Section->m_Jump;
    JumpInfo.TargetPC = BranchTarget();
    JumpInfo.JumpPC = m_CompilePC;
    JumpInfo.LinkLocation = JumpInfo.LinkLocation2 = nullptr;
    FlushCycles(m_RegWorkingSet);
    EmitTakenJump(JumpInfo.TargetPC, m_Opcode);
    FinishJump();
}

void CSljitRecompilerOps::JAL()
{
    J();
}

void CSljitRecompilerOps::SPECIAL_JR()
{
    const bool Link = m_Opcode.funct == R4300i_SPECIAL_JALR;
    const Operand SavedTarget = { SLJIT_MEM1(SLJIT_SP), LocalTarget };

    if (m_NextInstruction == NORMAL)
    {
        if (AtPageEnd())
        {
            Op1(SLJIT_MOV32, Host(SLJIT_R2), Src(m_Opcode.rs));
            if (Link)
            {
                EmitLink(m_Opcode.rd);
            }
            EmitOverflow(SljitHelpers::OverflowTestTimer);
            return;
        }
        m_EarlyTarget = DelaySlotWrites(m_CompilePC, m_Opcode.rs, 0) || (Link && m_Opcode.rd == m_Opcode.rs);
        if (m_EarlyTarget)
        {
            Op1(SLJIT_MOV32, Host(SLJIT_R0), Src(m_Opcode.rs));
            Op1(SLJIT_MOV32, SavedTarget, Host(SLJIT_R0));
        }
        if (Link)
        {
            EmitLink(m_Opcode.rd);
        }
        m_JumpTestsTimer = true;
        m_NextInstruction = DO_DELAY_SLOT;
        return;
    }

    m_JumpTestsTimer = false;
    FlushCycles(m_RegWorkingSet);
    Op1(SLJIT_MOV32, Host(SLJIT_R0), m_EarlyTarget ? SavedTarget : Src(m_Opcode.rs));
    Op1(SLJIT_MOV32, State(&g_Reg->m_PROGRAM_COUNTER), Host(SLJIT_R0));
    WriteBack(m_RegWorkingSet);
    EmitTimerCheck(NoPC);
    ExitCodeBlock();
    if (m_Section->m_JumpSection != nullptr)
    {
        m_Section->m_Jump.FallThrough = false;
        m_Section->m_Jump.LinkLocation = nullptr;
        m_Section->m_Cont.FallThrough = false;
        m_Section->m_Cont.LinkLocation = nullptr;
        m_Section->GenerateSectionLinkage();
    }
    m_NextInstruction = END_BLOCK;
}

void CSljitRecompilerOps::SPECIAL_JALR()
{
    SPECIAL_JR();
}

void CSljitRecompilerOps::SPECIAL_SYSCALL()
{
    InterpretExactTimer();
    if (m_NextInstruction == NORMAL)
    {
        m_NextInstruction = END_BLOCK;
    }
}

void CSljitRecompilerOps::Compile_TrapCompare(TRAP_COMPARE /*CompareType*/)
{
    InterpretExactTimer();
}

// Integer arithmetic

void CSljitRecompilerOps::Alu32(sljit_s32 Op, uint32_t Reg, Operand Source1, Operand Source2)
{
    if (Reg != 0)
    {
        sljit_s32 Dst = Dest(Reg);
        Op2(Op, Host(Dst), Source1, Source2);
        CommitSigned32(Reg, Dst);
    }
}

void CSljitRecompilerOps::Alu64(sljit_s32 Op, uint32_t Reg, Operand Source1, Operand Source2)
{
    if (Reg != 0)
    {
        sljit_s32 Dst = Dest(Reg);
        Op2(Op, Host(Dst), Source1, Source2);
        Commit(Reg, Dst);
    }
}

void CSljitRecompilerOps::SetIfLess(uint32_t Reg, Operand Source1, Operand Source2, bool Signed)
{
    if (Reg != 0)
    {
        sljit_s32 Dst = Dest(Reg);
        sljit_emit_op2u(m_Compiler, SLJIT_SUB | (Signed ? SLJIT_SET_SIG_LESS : SLJIT_SET_LESS), Source1.Reg, Source1.Value, Source2.Reg, Source2.Value);
        sljit_emit_op_flags(m_Compiler, SLJIT_MOV, Dst, 0, Signed ? SLJIT_SIG_LESS : SLJIT_LESS);
        Commit(Reg, Dst);
    }
}

void CSljitRecompilerOps::ADDI() { ADDIU(); }

void CSljitRecompilerOps::ADDIU()
{
    const Operand Source = Src(m_Opcode.rs);
    const size_t Slot = m_RegWorkingSet.Find(CRegInfo::Gpr, CRegInfo::StackPointer);
    const bool KeepPointer = m_Opcode.rs == 29 && m_Opcode.rt == 29 && Slot != CRegInfo::NoSlot;
    const CRegInfo::SLOT Pointer = KeepPointer ? m_RegWorkingSet.m_Slots[CRegInfo::Gpr][Slot] : CRegInfo::SLOT();

    Alu32(SLJIT_ADD32, m_Opcode.rt, Source, Imm((int16_t)m_Opcode.immediate));
    if (KeepPointer)
    {
        const Operand HostPointer = Host(HostReg(CRegInfo::Gpr, Slot));
        Op2(SLJIT_ADD, HostPointer, HostPointer, Imm((int16_t)m_Opcode.immediate));
        m_RegWorkingSet.m_Slots[CRegInfo::Gpr][Slot] = Pointer;
    }
}

void CSljitRecompilerOps::SLTI() { SetIfLess(m_Opcode.rt, Src(m_Opcode.rs), Imm((int16_t)m_Opcode.immediate), true); }
void CSljitRecompilerOps::SLTIU() { SetIfLess(m_Opcode.rt, Src(m_Opcode.rs), Imm((int16_t)m_Opcode.immediate), false); }
void CSljitRecompilerOps::ANDI() { Alu64(SLJIT_AND, m_Opcode.rt, Src(m_Opcode.rs), Imm((uint16_t)m_Opcode.immediate)); }
void CSljitRecompilerOps::ORI() { Alu64(SLJIT_OR, m_Opcode.rt, Src(m_Opcode.rs), Imm((uint16_t)m_Opcode.immediate)); }
void CSljitRecompilerOps::XORI() { Alu64(SLJIT_XOR, m_Opcode.rt, Src(m_Opcode.rs), Imm((uint16_t)m_Opcode.immediate)); }
void CSljitRecompilerOps::DADDIU() { Alu64(SLJIT_ADD, m_Opcode.rt, Src(m_Opcode.rs), Imm((int16_t)m_Opcode.immediate)); }

void CSljitRecompilerOps::LUI()
{
    if (m_Opcode.rt != 0)
    {
        sljit_s32 Dst = Dest(m_Opcode.rt);
        Op1(SLJIT_MOV, Host(Dst), Imm((int32_t)((uint32_t)m_Opcode.immediate << 16)));
        Commit(m_Opcode.rt, Dst);
    }
}

void CSljitRecompilerOps::SPECIAL_SLL() { Alu32(SLJIT_SHL32, m_Opcode.rd, Src(m_Opcode.rt), Imm(m_Opcode.sa)); }
void CSljitRecompilerOps::SPECIAL_SRL() { Alu32(SLJIT_LSHR32, m_Opcode.rd, Src(m_Opcode.rt), Imm(m_Opcode.sa)); }
void CSljitRecompilerOps::SPECIAL_SRA() { Alu32(SLJIT_ASHR32, m_Opcode.rd, Src(m_Opcode.rt), Imm(m_Opcode.sa)); }
void CSljitRecompilerOps::SPECIAL_SLLV() { Alu32(SLJIT_MSHL32, m_Opcode.rd, Src(m_Opcode.rt), Src(m_Opcode.rs)); }
void CSljitRecompilerOps::SPECIAL_SRLV() { Alu32(SLJIT_MLSHR32, m_Opcode.rd, Src(m_Opcode.rt), Src(m_Opcode.rs)); }
void CSljitRecompilerOps::SPECIAL_SRAV() { Alu32(SLJIT_MASHR32, m_Opcode.rd, Src(m_Opcode.rt), Src(m_Opcode.rs)); }
void CSljitRecompilerOps::SPECIAL_DSLLV() { Alu64(SLJIT_MSHL, m_Opcode.rd, Src(m_Opcode.rt), Src(m_Opcode.rs)); }
void CSljitRecompilerOps::SPECIAL_DSRLV() { Alu64(SLJIT_MLSHR, m_Opcode.rd, Src(m_Opcode.rt), Src(m_Opcode.rs)); }
void CSljitRecompilerOps::SPECIAL_DSRAV() { Alu64(SLJIT_MASHR, m_Opcode.rd, Src(m_Opcode.rt), Src(m_Opcode.rs)); }
void CSljitRecompilerOps::SPECIAL_DSLL() { Alu64(SLJIT_SHL, m_Opcode.rd, Src(m_Opcode.rt), Imm(m_Opcode.sa)); }
void CSljitRecompilerOps::SPECIAL_DSRL() { Alu64(SLJIT_LSHR, m_Opcode.rd, Src(m_Opcode.rt), Imm(m_Opcode.sa)); }
void CSljitRecompilerOps::SPECIAL_DSRA() { Alu64(SLJIT_ASHR, m_Opcode.rd, Src(m_Opcode.rt), Imm(m_Opcode.sa)); }
void CSljitRecompilerOps::SPECIAL_DSLL32() { Alu64(SLJIT_SHL, m_Opcode.rd, Src(m_Opcode.rt), Imm(m_Opcode.sa + 32)); }
void CSljitRecompilerOps::SPECIAL_DSRL32() { Alu64(SLJIT_LSHR, m_Opcode.rd, Src(m_Opcode.rt), Imm(m_Opcode.sa + 32)); }
void CSljitRecompilerOps::SPECIAL_DSRA32() { Alu64(SLJIT_ASHR, m_Opcode.rd, Src(m_Opcode.rt), Imm(m_Opcode.sa + 32)); }

void CSljitRecompilerOps::SPECIAL_ADD() { SPECIAL_ADDU(); }
void CSljitRecompilerOps::SPECIAL_ADDU() { Alu32(SLJIT_ADD32, m_Opcode.rd, Src(m_Opcode.rs), Src(m_Opcode.rt)); }
void CSljitRecompilerOps::SPECIAL_SUB() { SPECIAL_SUBU(); }
void CSljitRecompilerOps::SPECIAL_SUBU() { Alu32(SLJIT_SUB32, m_Opcode.rd, Src(m_Opcode.rs), Src(m_Opcode.rt)); }
void CSljitRecompilerOps::SPECIAL_AND() { Alu64(SLJIT_AND, m_Opcode.rd, Src(m_Opcode.rs), Src(m_Opcode.rt)); }
void CSljitRecompilerOps::SPECIAL_OR() { Alu64(SLJIT_OR, m_Opcode.rd, Src(m_Opcode.rs), Src(m_Opcode.rt)); }
void CSljitRecompilerOps::SPECIAL_XOR() { Alu64(SLJIT_XOR, m_Opcode.rd, Src(m_Opcode.rs), Src(m_Opcode.rt)); }
void CSljitRecompilerOps::SPECIAL_SLT() { SetIfLess(m_Opcode.rd, Src(m_Opcode.rs), Src(m_Opcode.rt), true); }
void CSljitRecompilerOps::SPECIAL_SLTU() { SetIfLess(m_Opcode.rd, Src(m_Opcode.rs), Src(m_Opcode.rt), false); }
void CSljitRecompilerOps::SPECIAL_DADD() { SPECIAL_DADDU(); }
void CSljitRecompilerOps::SPECIAL_DADDU() { Alu64(SLJIT_ADD, m_Opcode.rd, Src(m_Opcode.rs), Src(m_Opcode.rt)); }
void CSljitRecompilerOps::SPECIAL_DSUB() { SPECIAL_DSUBU(); }
void CSljitRecompilerOps::SPECIAL_DSUBU() { Alu64(SLJIT_SUB, m_Opcode.rd, Src(m_Opcode.rs), Src(m_Opcode.rt)); }

void CSljitRecompilerOps::SPECIAL_NOR()
{
    if (m_Opcode.rd != 0)
    {
        Operand Source1 = Src(m_Opcode.rs), Source2 = Src(m_Opcode.rt);
        sljit_s32 Dst = Dest(m_Opcode.rd);
        Op2(SLJIT_OR, Host(Dst), Source1, Source2);
        Op2(SLJIT_XOR, Host(Dst), Host(Dst), Imm(-1));
        Commit(m_Opcode.rd, Dst);
    }
}

// Multiply and divide

void CSljitRecompilerOps::SPECIAL_MFLO()
{
    if (m_Opcode.rd != 0)
    {
        sljit_s32 Dst = Dest(m_Opcode.rd);
        Op1(SLJIT_MOV, Host(Dst), State(m_Opcode.funct == R4300i_SPECIAL_MFLO ? &g_Reg->m_LO : &g_Reg->m_HI));
        Commit(m_Opcode.rd, Dst);
    }
}

void CSljitRecompilerOps::SPECIAL_MTLO()
{
    Op1(SLJIT_MOV, State(m_Opcode.funct == R4300i_SPECIAL_MTLO ? &g_Reg->m_LO : &g_Reg->m_HI), Src(m_Opcode.rs));
}

void CSljitRecompilerOps::SPECIAL_MFHI() { SPECIAL_MFLO(); }
void CSljitRecompilerOps::SPECIAL_MTHI() { SPECIAL_MTLO(); }

void CSljitRecompilerOps::Multiply32(sljit_s32 Extend)
{
    Op1(Extend, Host(SLJIT_R0), Src(m_Opcode.rs));
    Op1(Extend, Host(SLJIT_R1), Src(m_Opcode.rt));
    Op2(SLJIT_MUL, Host(SLJIT_R0), Host(SLJIT_R0), Host(SLJIT_R1));
    Op1(SLJIT_MOV_S32, Host(SLJIT_R1), Host(SLJIT_R0));
    Op1(SLJIT_MOV, State(&g_Reg->m_LO), Host(SLJIT_R1));
    Op2(SLJIT_ASHR, Host(SLJIT_R0), Host(SLJIT_R0), Imm(32));
    Op1(SLJIT_MOV, State(&g_Reg->m_HI), Host(SLJIT_R0));
}

void CSljitRecompilerOps::Multiply64(sljit_s32 Op)
{
    Op1(SLJIT_MOV, Host(SLJIT_R0), Src(m_Opcode.rs));
    Op1(SLJIT_MOV, Host(SLJIT_R1), Src(m_Opcode.rt));
    sljit_emit_op0(m_Compiler, Op);
    Op1(SLJIT_MOV, State(&g_Reg->m_LO), Host(SLJIT_R0));
    Op1(SLJIT_MOV, State(&g_Reg->m_HI), Host(SLJIT_R1));
}

void CSljitRecompilerOps::SPECIAL_MULT() { Multiply32(SLJIT_MOV_S32); }
void CSljitRecompilerOps::SPECIAL_MULTU() { Multiply32(SLJIT_MOV_U32); }
void CSljitRecompilerOps::SPECIAL_DMULT() { Multiply64(SLJIT_LMUL_SW); }
void CSljitRecompilerOps::SPECIAL_DMULTU() { Multiply64(SLJIT_LMUL_UW); }

void CSljitRecompilerOps::Divide(sljit_s32 Op, bool Is32Bit, bool Signed)
{
    const sljit_s32 Size = Is32Bit ? SLJIT_32 : 0;

    Op1(Is32Bit ? SLJIT_MOV32 : SLJIT_MOV, Host(SLJIT_R1), Src(m_Opcode.rt));
    Op1(Is32Bit ? SLJIT_MOV32 : SLJIT_MOV, Host(SLJIT_R0), Src(m_Opcode.rs));
    sljit_jump * ByZero = Compare(SLJIT_EQUAL | Size, Host(SLJIT_R1), Imm(0));
    sljit_jump * ByMinusOne = nullptr;
    sljit_jump * Done = nullptr;
    if (Signed)
    {
        // The host faults on the smallest number divided by -1
        ByMinusOne = Compare(SLJIT_EQUAL | Size, Host(SLJIT_R1), Imm(-1));
    }
    sljit_emit_op0(m_Compiler, Op);
    if (Signed)
    {
        Done = Jump(SLJIT_JUMP);
        SetHere(ByMinusOne);
        Op2(SLJIT_SUB | Size, Host(SLJIT_R0), Imm(0), Host(SLJIT_R0));
        Op1(SLJIT_MOV, Host(SLJIT_R1), Imm(0));
    }
    if (Is32Bit)
    {
        sljit_jump * NotZero = Jump(SLJIT_JUMP);
        SetHere(ByZero);
        Op1(SLJIT_MOV, Host(SLJIT_R0), Imm(0));
        Op1(SLJIT_MOV, Host(SLJIT_R1), Imm(0));
        SetHere(NotZero);
    }
    if (Done != nullptr)
    {
        SetHere(Done);
    }
    if (Is32Bit)
    {
        Op1(SLJIT_MOV_S32, Host(SLJIT_R0), Host(SLJIT_R0));
        Op1(SLJIT_MOV_S32, Host(SLJIT_R1), Host(SLJIT_R1));
    }
    Op1(SLJIT_MOV, State(&g_Reg->m_LO), Host(SLJIT_R0));
    Op1(SLJIT_MOV, State(&g_Reg->m_HI), Host(SLJIT_R1));
    if (!Is32Bit)
    {
        SetHere(ByZero);
    }
}

void CSljitRecompilerOps::SPECIAL_DIV() { Divide(SLJIT_DIVMOD_S32, true, true); }
void CSljitRecompilerOps::SPECIAL_DIVU() { Divide(SLJIT_DIVMOD_U32, true, false); }
void CSljitRecompilerOps::SPECIAL_DDIV() { Divide(SLJIT_DIVMOD_SW, false, true); }
void CSljitRecompilerOps::SPECIAL_DDIVU() { Divide(SLJIT_DIVMOD_UW, false, false); }

// Memory

// Caches what EmitAddress() needs, so that it does not change the working set
void CSljitRecompilerOps::PrepareAddress()
{
    if (!m_CacheRegisters || !UsesStackPointer(m_Opcode))
    {
        Src(m_Opcode.base);
        return;
    }
    size_t Slot = m_RegWorkingSet.Find(CRegInfo::Gpr, CRegInfo::StackPointer);
    if (Slot == CRegInfo::NoSlot)
    {
        const Operand Register = Src(29);
        Slot = Allocate(CRegInfo::Gpr, CRegInfo::StackPointer);
        EmitStackPointer(HostReg(CRegInfo::Gpr, Slot), Register);
    }
    m_RegWorkingSet.Touch(CRegInfo::Gpr, Slot);
}

CSljitRecompilerOps::MemoryAccess CSljitRecompilerOps::EmitAddress(Access Type, uint32_t Swizzle)
{
    MemoryAccess Memory = {};
    PrepareAddress();
    const bool ShiftRight = m_Opcode.op == R4300i_LWR || m_Opcode.op == R4300i_SWR;
    const bool Unaligned = m_Opcode.op == R4300i_LWL || m_Opcode.op == R4300i_SWL || ShiftRight;
    const size_t Pointer = m_RegWorkingSet.Find(CRegInfo::Gpr, CRegInfo::StackPointer);
    if (Pointer != CRegInfo::NoSlot && UsesStackPointer(m_Opcode))
    {
        // The stack is aligned, so the offset can be swizzled instead of the address
        const int32_t Offset = (int16_t)m_Opcode.offset;
        Memory.Address = { SLJIT_MEM1(HostReg(CRegInfo::Gpr, Pointer)), Unaligned ? Offset & ~3 : Offset ^ (int32_t)Swizzle };
        Memory.Shift = Imm(8 * ((Offset & 3) ^ (ShiftRight ? 3 : 0)));
        return Memory;
    }

    Op2(SLJIT_ADD32, Host(SLJIT_R0), Src(m_Opcode.base), Imm((int16_t)m_Opcode.offset));
    Op2(SLJIT_LSHR32, Host(SLJIT_R1), Host(SLJIT_R0), Imm(12));
    Op1(SLJIT_MOV_U32, Host(SLJIT_R1), Host(SLJIT_R1));
    if (Type == Access::Write)
    {
        Op2(SLJIT_ADD, Host(SLJIT_R1), Host(SLJIT_R1), Imm(CStateRegion::TlbMapEntries));
    }
    Op1(SLJIT_MOV_P, Host(SLJIT_R1), { SLJIT_MEM2(Base, SLJIT_R1), SLJIT_POINTER_SHIFT });

    Memory.NoTlbEntry = Compare(SLJIT_EQUAL, Host(SLJIT_R1), Imm(-1));
    if (Unaligned)
    {
        // The number of bits to shift by goes to R2, the aligned address to R0
        Op2(SLJIT_AND32, Host(SLJIT_R2), Host(SLJIT_R0), Imm(3));
        if (ShiftRight)
        {
            Op2(SLJIT_XOR32, Host(SLJIT_R2), Host(SLJIT_R2), Imm(3));
        }
        Op2(SLJIT_SHL32, Host(SLJIT_R2), Host(SLJIT_R2), Imm(3));
        Op2(SLJIT_AND32, Host(SLJIT_R0), Host(SLJIT_R0), Imm(~3));
        Memory.Shift = Host(SLJIT_R2);
    }
    if (Swizzle != 0)
    {
        Op2(SLJIT_XOR32, Host(SLJIT_R0), Host(SLJIT_R0), Imm(Swizzle));
    }
    // The N64 address wraps at 32 bits, the host address does not
    Op1(SLJIT_MOV_U32, Host(SLJIT_R0), Host(SLJIT_R0));
    Op2(SLJIT_ADD, Host(SLJIT_R0), Host(SLJIT_R0), Host(SLJIT_R1));
    Memory.Address = { SLJIT_MEM1(SLJIT_R0), 0 };
    return Memory;
}

void CSljitRecompilerOps::AccessMemory(MemoryAccess & Memory, sljit_s32 Op, Operand Dst, Operand Source)
{
    sljit_label * Label = FaultRedirect::EmitAccess(m_Compiler, [&]()
    {
        if (Op == SLJIT_MOV_F32)
        {
            Fop1(Op, Dst, Source);
        }
        else
        {
            Op1(Op, Dst, Source);
        }
    });
    (Memory.Instruction == nullptr ? Memory.Instruction : Memory.SecondInstruction) = Label;
}

/*
 * Before is the state at the access. The host registers cannot be allocated
 * between the access and here, as the cold path would miss that code.
 */
void CSljitRecompilerOps::AddColdAccess(const MemoryAccess & Memory, const CRegInfo & Before, uint32_t LoadedReg)
{
    sljit_label * Continue = sljit_emit_label(m_Compiler);
    const CRegInfo After = m_RegWorkingSet;
    const OPCODE Opcode = m_Opcode;
    const uint32_t PC = m_CompilePC;
    const uint32_t Cycles = PendingCycles();
#ifdef LUNA_JIT_COMPARE
    const uint32_t Flags = DelaySlotFlags() | SljitHelpers::ExactTimer;
#else
    const uint32_t Flags = DelaySlotFlags();
#endif

    m_ColdPaths.push_back([=]()
    {
        FaultRedirect::EmitMarker(m_Compiler, Memory.Instruction);
        if (Memory.SecondInstruction != nullptr)
        {
            FaultRedirect::EmitMarker(m_Compiler, Memory.SecondInstruction);
        }
        if (Memory.NoTlbEntry != nullptr)
        {
            SetHere(Memory.NoTlbEntry);
        }
        StoreDirty(Before);
        CallInterpreter(Opcode, PC, Cycles, Flags);
        ReloadClobbered(After, LoadedReg);
        sljit_set_label(Jump(SLJIT_JUMP), Continue);
    });
}

bool CSljitRecompilerOps::InterpretMemory(Access Type) const
{
    return isDebugging() && (Type == Access::Read ? HaveReadBP() : HaveWriteBP());
}

void CSljitRecompilerOps::Load(sljit_s32 Op, uint32_t Swizzle)
{
    if (InterpretMemory(Access::Read))
    {
        InterpretExactTimer();
        return;
    }
    PrepareAddress();
    sljit_s32 Dst = Dest(m_Opcode.rt);
    const CRegInfo Before = m_RegWorkingSet;
    MemoryAccess Memory = EmitAddress(Access::Read, Swizzle);
    AccessMemory(Memory, Op, Host(Dst), Memory.Address);
    if (m_Opcode.op == R4300i_LD)
    {
        Op2(SLJIT_ROTL, Host(Dst), Host(Dst), Imm(32));
    }
    if (m_Opcode.rt != 0)
    {
        Commit(m_Opcode.rt, Dst);
    }
    AddColdAccess(Memory, Before, m_Opcode.rt);
}

void CSljitRecompilerOps::Store(sljit_s32 Op, uint32_t Swizzle)
{
    if (InterpretMemory(Access::Write) || (m_Opcode.op == R4300i_SW && RamProducingEntropyBits != 0))
    {
        InterpretExactTimer();
        return;
    }
    Operand Value = Src(m_Opcode.rt);
    if (m_Opcode.op == R4300i_SD)
    {
        Op2(SLJIT_ROTL, Host(SLJIT_R2), Value, Imm(32));
        Value = Host(SLJIT_R2);
    }
    else if (!m_CacheRegisters || m_Opcode.rt == 0)
    {
        // The value has to be in a register, otherwise SLJIT loads it as a part of the access
        Op1(SLJIT_MOV, Host(SLJIT_R2), Value);
        Value = Host(SLJIT_R2);
    }
    MemoryAccess Memory = EmitAddress(Access::Write, Swizzle);
    AccessMemory(Memory, Op, Memory.Address, Value);
    AddColdAccess(Memory, m_RegWorkingSet, 0);
}

void CSljitRecompilerOps::LB() { Load(SLJIT_MOV_S8, 3); }
void CSljitRecompilerOps::LBU() { Load(SLJIT_MOV_U8, 3); }
void CSljitRecompilerOps::LH() { Load(SLJIT_MOV_S16, 2); }
void CSljitRecompilerOps::LHU() { Load(SLJIT_MOV_U16, 2); }
void CSljitRecompilerOps::LW() { Load(SLJIT_MOV_S32, 0); }
void CSljitRecompilerOps::LWU() { Load(SLJIT_MOV_U32, 0); }
void CSljitRecompilerOps::LD() { Load(SLJIT_MOV, 0); }
void CSljitRecompilerOps::SB() { Store(SLJIT_MOV_U8, 3); }
void CSljitRecompilerOps::SH() { Store(SLJIT_MOV_U16, 2); }
void CSljitRecompilerOps::SW() { Store(SLJIT_MOV32, 0); }
void CSljitRecompilerOps::SD() { Store(SLJIT_MOV, 0); }

void CSljitRecompilerOps::LoadUnaligned(bool Left)
{
    if (InterpretMemory(Access::Read))
    {
        InterpretExactTimer();
        return;
    }
    PrepareAddress();
    const Operand Old = Src(m_Opcode.rt);
    const sljit_s32 Dst = Dest(m_Opcode.rt);
    const CRegInfo Before = m_RegWorkingSet;
    MemoryAccess Memory = EmitAddress(Access::Read, 0);
    AccessMemory(Memory, SLJIT_MOV32, Host(SLJIT_R0), Memory.Address);

    const sljit_s32 Shift = Left ? SLJIT_SHL32 : SLJIT_LSHR32;
    Op2(Shift, Host(SLJIT_R0), Host(SLJIT_R0), Memory.Shift);
    Op2(Shift, Host(SLJIT_R1), Imm(-1), Memory.Shift);
    Op2(SLJIT_XOR32, Host(SLJIT_R1), Host(SLJIT_R1), Imm(-1));
    Op2(SLJIT_AND32, Host(SLJIT_R1), Host(SLJIT_R1), Old);
    Op2(SLJIT_OR32, Host(Dst), Host(SLJIT_R1), Host(SLJIT_R0));
    if (m_Opcode.rt != 0)
    {
        CommitSigned32(m_Opcode.rt, Dst);
    }
    AddColdAccess(Memory, Before, m_Opcode.rt);
}

void CSljitRecompilerOps::StoreUnaligned(bool Left)
{
    if (InterpretMemory(Access::Read) || InterpretMemory(Access::Write) || RamProducingEntropyBits != 0)
    {
        InterpretExactTimer();
        return;
    }
    const Operand Value = Src(m_Opcode.rt);
    MemoryAccess Memory = EmitAddress(Access::Write, 0);
    AccessMemory(Memory, SLJIT_MOV32, Host(SLJIT_R1), Memory.Address);

    const sljit_s32 Shift = Left ? SLJIT_LSHR32 : SLJIT_SHL32;
    Op2(Shift, Host(SLJIT_R3), Imm(-1), Memory.Shift);
    Op2(SLJIT_XOR32, Host(SLJIT_R3), Host(SLJIT_R3), Imm(-1));
    Op2(SLJIT_AND32, Host(SLJIT_R1), Host(SLJIT_R1), Host(SLJIT_R3));
    Op2(Shift, Host(SLJIT_R3), Value, Memory.Shift);
    Op2(SLJIT_OR32, Host(SLJIT_R1), Host(SLJIT_R1), Host(SLJIT_R3));
    AccessMemory(Memory, SLJIT_MOV32, Memory.Address, Host(SLJIT_R1));
    AddColdAccess(Memory, m_RegWorkingSet, 0);
}

void CSljitRecompilerOps::LWL() { LoadUnaligned(true); }
void CSljitRecompilerOps::LWR() { LoadUnaligned(false); }
void CSljitRecompilerOps::LDL() { InterpretExactTimer(); }
void CSljitRecompilerOps::LDR() { InterpretExactTimer(); }
void CSljitRecompilerOps::SWL() { StoreUnaligned(true); }
void CSljitRecompilerOps::SWR() { StoreUnaligned(false); }
void CSljitRecompilerOps::SDL() { InterpretExactTimer(); }
void CSljitRecompilerOps::SDR() { InterpretExactTimer(); }
void CSljitRecompilerOps::LL() { InterpretExactTimer(); }
void CSljitRecompilerOps::SC() { InterpretExactTimer(); }

void CSljitRecompilerOps::LWC1()
{
    CompileCop1Test();
    if (InterpretMemory(Access::Read))
    {
        InterpretExactTimer();
        return;
    }
    PrepareAddress();
    sljit_s32 Dst = FprDest(m_Opcode.ft, false);
    const CRegInfo Before = m_RegWorkingSet;
    MemoryAccess Memory = EmitAddress(Access::Read, 0);
    AccessMemory(Memory, SLJIT_MOV_F32, Host(Dst), Memory.Address);
    FprCommit(m_Opcode.ft, false, Dst);
    AddColdAccess(Memory, Before, 0);
}

void CSljitRecompilerOps::LDC1()
{
    CompileCop1Test();
    if (InterpretMemory(Access::Read))
    {
        InterpretExactTimer();
        return;
    }
    PrepareAddress();
    FprDest(m_Opcode.ft, true);
    const CRegInfo Before = m_RegWorkingSet;
    MemoryAccess Memory = EmitAddress(Access::Read, 0);
    AccessMemory(Memory, SLJIT_MOV, Host(SLJIT_R0), Memory.Address);
    Op2(SLJIT_ROTL, Host(SLJIT_R0), Host(SLJIT_R0), Imm(32));
    HostToFpr(m_Opcode.ft, true, SLJIT_R0);
    AddColdAccess(Memory, Before, 0);
}

void CSljitRecompilerOps::SWC1()
{
    CompileCop1Test();
    if (InterpretMemory(Access::Write) || RamProducingEntropyBits != 0)
    {
        InterpretExactTimer();
        return;
    }
    Operand Value = FprSrc(m_Opcode.ft, false, SLJIT_R2);
    if (!m_CacheRegisters)
    {
        Fop1(SLJIT_MOV_F32, Host(SLJIT_FR0), Value);
        Value = Host(SLJIT_FR0);
    }
    MemoryAccess Memory = EmitAddress(Access::Write, 0);
    AccessMemory(Memory, SLJIT_MOV_F32, Memory.Address, Value);
    AddColdAccess(Memory, m_RegWorkingSet, 0);
}

void CSljitRecompilerOps::SDC1()
{
    CompileCop1Test();
    if (InterpretMemory(Access::Write))
    {
        InterpretExactTimer();
        return;
    }
    FprToHost(SLJIT_R2, m_Opcode.ft, true);
    Op2(SLJIT_ROTL, Host(SLJIT_R2), Host(SLJIT_R2), Imm(32));
    MemoryAccess Memory = EmitAddress(Access::Write, 0);
    AccessMemory(Memory, SLJIT_MOV, Memory.Address, Host(SLJIT_R2));
    AddColdAccess(Memory, m_RegWorkingSet, 0);
}

void CSljitRecompilerOps::CACHE()
{
    if (g_Settings->LoadDword(Game_SMM_Cache) != 0 && (m_Opcode.rt == 0 || m_Opcode.rt == 16))
    {
        Op2(SLJIT_ADD32, Host(SLJIT_R0), Src(m_Opcode.base), Imm((int16_t)m_Opcode.offset));
        WriteBack(m_RegWorkingSet);
        DropClobbered(0);
        Call(SLJIT_ARGS1V(32), SLJIT_FUNC_ADDR(SljitHelpers::ClearCache));
    }
}

// Coprocessor 0

void CSljitRecompilerOps::COP0_MF()
{
    if (m_Opcode.rd == 1 || m_Opcode.rd == 9)
    {
        InterpretExactTimer();
        return;
    }
    if (m_Opcode.rt != 0)
    {
        sljit_s32 Dst = Dest(m_Opcode.rt);
        Op1(SLJIT_MOV_S32, Host(Dst), State(&g_Reg->m_CP0[m_Opcode.rd]));
        Commit(m_Opcode.rt, Dst);
    }
}

void CSljitRecompilerOps::COP0_DMF()
{
    COP0_MF();
}

void CSljitRecompilerOps::COP0_MT()
{
    switch (m_Opcode.rd)
    {
    case 0: // Index
    case 2: // EntryLo0
    case 3: // EntryLo1
    case 5: // PageMask
    case 10: // Entry Hi
    case 14: // EPC
    case 16: // Config
    case 18: // WatchLo
    case 19: // WatchHi
    case 28: // Tag lo
    case 29: // Tag Hi
    case 30: // ErrEPC
        Op1(SLJIT_MOV32, State(&g_Reg->m_CP0[m_Opcode.rd]), Src(m_Opcode.rt));
        break;
    default:
        InterpretExactTimer();
        m_RegWorkingSet.SetFpuBeenUsed(false);
        break;
    }
}

void CSljitRecompilerOps::COP0_DMT()
{
    COP0_MT();
}

void CSljitRecompilerOps::COP0_CO_TLBR() { InterpretExactTimer(); }
void CSljitRecompilerOps::COP0_CO_TLBWI() { InterpretExactTimer(); }
void CSljitRecompilerOps::COP0_CO_TLBWR() { InterpretExactTimer(); }
void CSljitRecompilerOps::COP0_CO_TLBP() { InterpretExactTimer(); }

void CSljitRecompilerOps::COP0_CO_ERET()
{
    InterpretExactTimer();
    if (m_NextInstruction == NORMAL)
    {
        m_NextInstruction = END_BLOCK;
    }
}

// Coprocessor 1

void CSljitRecompilerOps::CompileCop1Test()
{
    if (m_RegWorkingSet.GetFpuBeenUsed())
    {
        return;
    }
    Operand Status = State(&g_Reg->STATUS_REGISTER);
    sljit_emit_op2u(m_Compiler, SLJIT_AND32 | SLJIT_SET_Z, Status.Reg, Status.Value, SLJIT_IMM, STATUS_CU1);
    sljit_jump * Unusable = Jump(SLJIT_ZERO);
    const CRegInfo RegSet = m_RegWorkingSet;
    const OPCODE Opcode = m_Opcode;
    const uint32_t PC = m_CompilePC;
    const uint32_t Cycles = PendingCycles();
    const uint32_t Flags = DelaySlotFlags() | SljitHelpers::ExactTimer;
    m_ColdPaths.push_back([=]()
    {
        // The interpreter raises the exception, so this does not return
        SetHere(Unusable);
        StoreDirty(RegSet);
        CallInterpreter(Opcode, PC, Cycles, Flags);
        ExitCodeBlock();
    });
    m_RegWorkingSet.SetFpuBeenUsed(true);
}

void CSljitRecompilerOps::COP1_MF()
{
    CompileCop1Test();
    if (m_Opcode.rt != 0)
    {
        const bool Double = m_Opcode.fmt == R4300i_COP1_DMF;
        sljit_s32 Dst = Dest(m_Opcode.rt);
        FprToHost(Dst, m_Opcode.fs, Double);
        if (Double)
        {
            Commit(m_Opcode.rt, Dst);
        }
        else
        {
            CommitSigned32(m_Opcode.rt, Dst);
        }
    }
}

void CSljitRecompilerOps::COP1_MT()
{
    CompileCop1Test();
    const bool Double = m_Opcode.fmt == R4300i_COP1_DMT;
    Operand Value = Src(m_Opcode.rt);
    if (!m_CacheRegisters || m_Opcode.rt == 0)
    {
        Op1(SLJIT_MOV, Host(SLJIT_R0), Value);
        Value = Host(SLJIT_R0);
    }
    HostToFpr(m_Opcode.fs, Double, Value.Reg);
}

void CSljitRecompilerOps::COP1_DMF() { COP1_MF(); }
void CSljitRecompilerOps::COP1_DMT() { COP1_MT(); }

void CSljitRecompilerOps::COP1_CF()
{
    CompileCop1Test();
    if (m_Opcode.rt != 0 && (m_Opcode.fs == 31 || m_Opcode.fs == 0))
    {
        sljit_s32 Dst = Dest(m_Opcode.rt);
        Op1(SLJIT_MOV_S32, Host(Dst), State(&g_Reg->m_FPCR[m_Opcode.fs]));
        Commit(m_Opcode.rt, Dst);
    }
}

void CSljitRecompilerOps::COP1_CT()
{
    CompileCop1Test();
    if (m_Opcode.fs == 31)
    {
        Interpret();
    }
}

void CSljitRecompilerOps::Arithmetic(sljit_s32 Op, bool Double, bool TwoSources)
{
    CompileCop1Test();
    const sljit_s32 Size = Double ? 0 : SLJIT_32;
    if (TwoSources)
    {
        Operand Source1, Source2;
        FprSources(Source1, Source2, Double);
        sljit_s32 Dst = FprDest(m_Opcode.fd, Double);
        // SLJIT swaps the operands in this case, then another NaN is returned
        const bool Swaps = Dst == Source2.Reg && Dst != Source1.Reg;
        Fop2(Op | Size, Host(Swaps ? SLJIT_FR0 : Dst), Source1, Source2);
        if (Swaps)
        {
            Fop1(SLJIT_MOV_F64 | Size, Host(Dst), Host(SLJIT_FR0));
        }
        FprCommit(m_Opcode.fd, Double, Dst);
    }
    else
    {
        Convert(Op | Size, Double, Double);
    }
}

// Opcodes with one source, the result only depends on fs
void CSljitRecompilerOps::Convert(sljit_s32 Op, bool FromDouble, bool ToDouble)
{
    Operand Source = FprSrc(m_Opcode.fs, FromDouble);
    sljit_s32 Dst = FprDest(m_Opcode.fd, ToDouble);
    Fop1(Op, Host(Dst), Source);
    FprCommit(m_Opcode.fd, ToDouble, Dst);
}

void CSljitRecompilerOps::ConvertInteger(sljit_s32 Op, bool FromDouble, bool ToDouble)
{
    CompileCop1Test();
    FprToHost(SLJIT_R0, m_Opcode.fs, FromDouble);
    sljit_s32 Dst = FprDest(m_Opcode.fd, ToDouble);
    Fop1(Op, Host(Dst), Host(SLJIT_R0));
    FprCommit(m_Opcode.fd, ToDouble, Dst);
}

void CSljitRecompilerOps::Move(bool Double)
{
    CompileCop1Test();
    Convert(Double ? SLJIT_MOV_F64 : SLJIT_MOV_F32, Double, Double);
}

void CSljitRecompilerOps::SquareRoot(bool Double)
{
    CompileCop1Test();
#if defined(SLJIT_CONFIG_X86_64) && SLJIT_CONFIG_X86_64
    const sljit_s32 Size = Double ? 0 : SLJIT_32;
    Fop1(SLJIT_MOV_F64 | Size, Host(SLJIT_FR0), FprSrc(m_Opcode.fs, Double));
    const uint8_t Xmm = (uint8_t)sljit_get_register_index(SLJIT_FLOAT_REGISTER, SLJIT_FR0);
    uint8_t Sqrt[] = { (uint8_t)(Double ? 0xF2 : 0xF3), 0x0F, 0x51, (uint8_t)(0xC0 | (Xmm << 3) | Xmm) };
    sljit_emit_op_custom(m_Compiler, Sqrt, sizeof(Sqrt));
    sljit_s32 Dst = FprDest(m_Opcode.fd, Double);
    if (Dst != SLJIT_FR0)
    {
        Fop1(SLJIT_MOV_F64 | Size, Host(Dst), Host(SLJIT_FR0));
    }
    FprCommit(m_Opcode.fd, Double, Dst);
#elif defined(SLJIT_CONFIG_ARM_64) && SLJIT_CONFIG_ARM_64
    const sljit_s32 Size = Double ? 0 : SLJIT_32;
    Fop1(SLJIT_MOV_F64 | Size, Host(SLJIT_FR0), FprSrc(m_Opcode.fs, Double));
    const uint32_t Vector = (uint32_t)sljit_get_register_index(SLJIT_FLOAT_REGISTER, SLJIT_FR0);
    uint32_t Fsqrt = (Double ? 0x1E61C000 : 0x1E21C000) | (Vector << 5) | Vector;
    sljit_emit_op_custom(m_Compiler, &Fsqrt, sizeof(Fsqrt));
    sljit_s32 Dst = FprDest(m_Opcode.fd, Double);
    if (Dst != SLJIT_FR0)
    {
        Fop1(SLJIT_MOV_F64 | Size, Host(Dst), Host(SLJIT_FR0));
    }
    FprCommit(m_Opcode.fd, Double, Dst);
#else
    Interpret();
#endif
}

void CSljitRecompilerOps::ToWord(bool Double, bool Truncate)
{
    CompileCop1Test();
    const sljit_s32 Size = Double ? 0 : SLJIT_32;
    if (Truncate)
    {
        Fop1(SLJIT_CONV_S32_FROM_F64 | Size, Host(SLJIT_R0), FprSrc(m_Opcode.fs, Double));
    }
    else
    {
#if defined(SLJIT_CONFIG_X86_64) && SLJIT_CONFIG_X86_64
        // SLJIT only truncates, this rounds as the current mode says
        Fop1(SLJIT_MOV_F64 | Size, Host(SLJIT_FR0), FprSrc(m_Opcode.fs, Double));
        const uint8_t Xmm = (uint8_t)sljit_get_register_index(SLJIT_FLOAT_REGISTER, SLJIT_FR0);
        const uint8_t Reg = (uint8_t)sljit_get_register_index(SLJIT_GP_REGISTER, SLJIT_R0);
        uint8_t Convert[] = { (uint8_t)(Double ? 0xF2 : 0xF3), 0x0F, 0x2D, (uint8_t)(0xC0 | (Reg << 3) | Xmm) };
        sljit_emit_op_custom(m_Compiler, Convert, sizeof(Convert));
#elif defined(SLJIT_CONFIG_ARM_64) && SLJIT_CONFIG_ARM_64
        // SLJIT only truncates, round as the current mode says before
        Fop1(SLJIT_MOV_F64 | Size, Host(SLJIT_FR0), FprSrc(m_Opcode.fs, Double));
        const uint32_t Vector = (uint32_t)sljit_get_register_index(SLJIT_FLOAT_REGISTER, SLJIT_FR0);
        uint32_t Frinti = (Double ? 0x1E67C000 : 0x1E27C000) | (Vector << 5) | Vector;
        sljit_emit_op_custom(m_Compiler, &Frinti, sizeof(Frinti));
        Fop1(SLJIT_CONV_S32_FROM_F64 | Size, Host(SLJIT_R0), Host(SLJIT_FR0));
#else
        Interpret();
        return;
#endif
    }
    HostToFpr(m_Opcode.fd, false, SLJIT_R0);
}

void CSljitRecompilerOps::CompareFloat(bool Double)
{
    static const sljit_s32 Conditions[8][2] =
    {
        { 0, 0 },
        { SLJIT_SET_UNORDERED, SLJIT_UNORDERED },
        { SLJIT_SET_UNORDERED_OR_EQUAL, SLJIT_UNORDERED_OR_EQUAL },
        { SLJIT_SET_UNORDERED_OR_EQUAL, SLJIT_UNORDERED_OR_EQUAL },
        { SLJIT_SET_UNORDERED_OR_LESS, SLJIT_UNORDERED_OR_LESS },
        { SLJIT_SET_UNORDERED_OR_LESS, SLJIT_UNORDERED_OR_LESS },
        { SLJIT_SET_UNORDERED_OR_LESS_EQUAL, SLJIT_UNORDERED_OR_LESS_EQUAL },
        { SLJIT_SET_UNORDERED_OR_LESS_EQUAL, SLJIT_UNORDERED_OR_LESS_EQUAL },
    };
    static_assert(FPCSR_C == 1 << 23, "The shift below creates FPCSR_C");

    CompileCop1Test();
    const sljit_s32 * Condition = Conditions[m_Opcode.funct & 7];
    const Operand Control = State(&g_Reg->m_FPCR[31]);
    if (Condition[0] != 0)
    {
        Operand Source1, Source2;
        FprSources(Source1, Source2, Double);
        Fop1(SLJIT_CMP_F64 | (Double ? 0 : SLJIT_32) | Condition[0], Source1, Source2);
        sljit_emit_op_flags(m_Compiler, SLJIT_MOV32, SLJIT_R0, 0, Condition[1]);
        Op2(SLJIT_SHL32, Host(SLJIT_R0), Host(SLJIT_R0), Imm(23));
    }
    Op2(SLJIT_AND32, Control, Control, Imm(~(sljit_sw)FPCSR_C));
    if (Condition[0] != 0)
    {
        Op2(SLJIT_OR32, Control, Control, Host(SLJIT_R0));
    }
}

void CSljitRecompilerOps::COP1_S_ADD() { Arithmetic(SLJIT_ADD_F64, false, true); }
void CSljitRecompilerOps::COP1_S_SUB() { Arithmetic(SLJIT_SUB_F64, false, true); }
void CSljitRecompilerOps::COP1_S_MUL() { Arithmetic(SLJIT_MUL_F64, false, true); }
void CSljitRecompilerOps::COP1_S_DIV() { Arithmetic(SLJIT_DIV_F64, false, true); }
void CSljitRecompilerOps::COP1_S_ABS() { Arithmetic(SLJIT_ABS_F64, false, false); }
void CSljitRecompilerOps::COP1_S_NEG() { Arithmetic(SLJIT_NEG_F64, false, false); }
void CSljitRecompilerOps::COP1_S_SQRT() { SquareRoot(false); }
void CSljitRecompilerOps::COP1_S_MOV() { Move(false); }
void CSljitRecompilerOps::COP1_S_TRUNC_W() { ToWord(false, true); }
void CSljitRecompilerOps::COP1_S_CVT_W() { ToWord(false, false); }
void CSljitRecompilerOps::COP1_S_CMP() { CompareFloat(false); }
void CSljitRecompilerOps::COP1_S_ROUND_L() { Interpret(); }
void CSljitRecompilerOps::COP1_S_TRUNC_L() { Interpret(); }
void CSljitRecompilerOps::COP1_S_CEIL_L() { Interpret(); }
void CSljitRecompilerOps::COP1_S_FLOOR_L() { Interpret(); }
void CSljitRecompilerOps::COP1_S_ROUND_W() { Interpret(); }
void CSljitRecompilerOps::COP1_S_CEIL_W() { Interpret(); }
void CSljitRecompilerOps::COP1_S_FLOOR_W() { Interpret(); }
void CSljitRecompilerOps::COP1_S_CVT_L() { Interpret(); }

void CSljitRecompilerOps::COP1_D_ADD() { Arithmetic(SLJIT_ADD_F64, true, true); }
void CSljitRecompilerOps::COP1_D_SUB() { Arithmetic(SLJIT_SUB_F64, true, true); }
void CSljitRecompilerOps::COP1_D_MUL() { Arithmetic(SLJIT_MUL_F64, true, true); }
void CSljitRecompilerOps::COP1_D_DIV() { Arithmetic(SLJIT_DIV_F64, true, true); }
void CSljitRecompilerOps::COP1_D_ABS() { Arithmetic(SLJIT_ABS_F64, true, false); }
void CSljitRecompilerOps::COP1_D_NEG() { Arithmetic(SLJIT_NEG_F64, true, false); }
void CSljitRecompilerOps::COP1_D_SQRT() { SquareRoot(true); }
void CSljitRecompilerOps::COP1_D_MOV() { Move(true); }
void CSljitRecompilerOps::COP1_D_TRUNC_W() { ToWord(true, true); }
void CSljitRecompilerOps::COP1_D_CVT_W() { ToWord(true, false); }
void CSljitRecompilerOps::COP1_D_CMP() { CompareFloat(true); }
void CSljitRecompilerOps::COP1_D_ROUND_L() { Interpret(); }
void CSljitRecompilerOps::COP1_D_TRUNC_L() { Interpret(); }
void CSljitRecompilerOps::COP1_D_CEIL_L() { Interpret(); }
void CSljitRecompilerOps::COP1_D_FLOOR_L() { Interpret(); }
void CSljitRecompilerOps::COP1_D_ROUND_W() { Interpret(); }
void CSljitRecompilerOps::COP1_D_CEIL_W() { Interpret(); }
void CSljitRecompilerOps::COP1_D_FLOOR_W() { Interpret(); }
void CSljitRecompilerOps::COP1_D_CVT_L() { Interpret(); }

void CSljitRecompilerOps::COP1_S_CVT_D()
{
    CompileCop1Test();
    Convert(SLJIT_CONV_F64_FROM_F32, false, true);
}

void CSljitRecompilerOps::COP1_D_CVT_S()
{
    CompileCop1Test();
    Convert(SLJIT_CONV_F32_FROM_F64, true, false);
}

void CSljitRecompilerOps::COP1_W_CVT_S() { ConvertInteger(SLJIT_CONV_F32_FROM_S32, false, false); }
void CSljitRecompilerOps::COP1_W_CVT_D() { ConvertInteger(SLJIT_CONV_F64_FROM_S32, false, true); }
void CSljitRecompilerOps::COP1_L_CVT_S() { ConvertInteger(SLJIT_CONV_F32_FROM_SW, true, false); }
void CSljitRecompilerOps::COP1_L_CVT_D() { ConvertInteger(SLJIT_CONV_F64_FROM_SW, true, true); }
