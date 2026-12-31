#include "stdafx.h"
#include <Common/MemoryManagement.h>
#include <Project64-core/N64System/Mips/MemoryVirtualMem.h>
#include <Project64-core/N64System/Recompiler/Recompiler.h>
#include <Project64-core/N64System/Recompiler/RecompilerCodeLog.h>
#include <Project64-core/N64System/SystemGlobals.h>
#include <Project64-core/N64System/N64System.h>
#ifdef LUNA_SLJIT
#include <Project64-core/N64System/Recompiler/sljit/FaultRedirect.h>
#include <algorithm>
#endif
#ifndef _WIN32
#include <stdlib.h>
#endif
#ifdef __arm__
#include <Project64-core/N64System/Recompiler/Arm/ArmOpCode.h>
#endif

#if defined(__i386__) || defined(_M_IX86) || (defined(DOWS) && !defined(_M_ARM64))

static bool handleSSE(uint32_t memAddress, const uint8_t* typePos)
{
    size_t amount = 0;

    uint8_t prefix = 0;
    if (*typePos == 0x66 || *typePos == 0xF2 || *typePos == 0xF3)
    {
        prefix = *typePos++;
    }

    if (0xf != *typePos++)
        return false;

    if (0x11 == *typePos)
    {
        if (0xf3 == prefix)
        {
            // MOVSS
            amount = 4;
        }
        else if (0xf2 == prefix)
        {
            // MOVSD
            amount = 8;
        }
        else
        {
            // MOVUPS or MOVUPD
            amount = 16;
        }
    }

    if (0x13 == *typePos)
    {
        // MOVLPS
        amount = 8;
    }

    if (0x17 == *(typePos + 1))
    {
        // MOVHPS
        amount = 8;
    }

    if (0x29 == *(typePos + 1))
    {
        // MOVAPS
        amount = 16;
    }

    if (0x2b == *(typePos + 1))
    {
        // MOVNTPS or MOVNTPD
        amount = 16;
    }

    if (0x7f == *(typePos + 1))
    {
        // MOVDQA or MOVDQU
        amount = 16;
    }

    if (0xe7 == *(typePos + 1))
    {
        // MOVNTDQ
        amount = 16;
    }

    if (!amount)
        return false;

    for (uint32_t count = (memAddress & ~(uint32_t)(HostPageSize - 1)); count < (memAddress + amount); count += HostPageSize)
    {
        g_Recompiler->ClearRecompCode_Phys(count, HostPageSize, CRecompiler::Remove_ProtectedMem);
    }

    return true;
}

bool CMipsMemoryVM::FilterX86Exception(uint32_t MemAddress, X86_CONTEXT & context)
{
    WriteTrace(TraceExceptionHandler, TraceVerbose, "MemAddress: %X", MemAddress);
    uint32_t * Reg;

    if (g_MMU == nullptr)
    {
        WriteTrace(TraceExceptionHandler, TraceError, "g_MMU == nullptr");
        g_Notify->BreakPoint(__FILE__, __LINE__);
        return false;
    }

    if ((int32_t)(MemAddress) < 0 || MemAddress > 0x1FFFFFFF)
    {
        WriteTrace(TraceExceptionHandler, TraceError, "Invalid memory address: %X", MemAddress);
        if (HaveDebugger())
        {
            g_Notify->BreakPoint(__FILE__, __LINE__);
        }
        return false;
    }

    uint8_t * TypePos = (uint8_t *)*(context.Eip);
    WriteTrace(TraceExceptionHandler, TraceVerbose, "TypePos[0] = %02X TypePos[1] = %02X", TypePos[0], TypePos[2]);

    Reg = nullptr;
    if (*TypePos == 0xF3 && (*(TypePos + 1) == 0xA4 || *(TypePos + 1) == 0xA5))
    {
        uint32_t Start = (*context.Edi - (uint32_t)g_MMU->m_RDRAM);
        uint32_t End = Start + *context.Ecx;
        if ((int32_t)Start < 0)
        {
            if (HaveDebugger())
            {
                g_Notify->BreakPoint(__FILE__, __LINE__);
            }
            return false;
        }
#ifdef CFB_READ
        uint32_t count, OldProtect;
        if (Start >= CFBStart && End < CFBEnd)
        {
            for (count = Start; count < End; count += 0x1000)
            {
                VirtualProtect(m_RDRAM + count, 4, PAGE_READONLY, &OldProtect);
                if (FrameBufferRead)
                {
                    FrameBufferRead(count & ~0xFFF);
                }
            }
            return EXCEPTION_CONTINUE_EXECUTION;
        }
#endif
        if (End < g_MMU->RdramSize() && g_Recompiler)
        {
            for (uint32_t count = (Start & ~(uint32_t)(HostPageSize - 1)); count < End; count += HostPageSize)
            {
                g_Recompiler->ClearRecompCode_Phys(count, HostPageSize, CRecompiler::Remove_ProtectedMem);
            }
            return true;
        }
        if (Start >= 0x04000000 && End < 0x04002000 && g_Recompiler)
        {
            g_Recompiler->ClearRecompCode_Phys(Start & ~0xFFF, 0x1000, CRecompiler::Remove_ProtectedMem);
            return true;
        }
        if (HaveDebugger())
        {
            g_Notify->BreakPoint(__FILE__, __LINE__);
        }
        return false;
    }

    if (handleSSE(MemAddress, TypePos))
    {
        return true;
    }

    uint8_t * ReadPos;
    if (*TypePos == 0x0F && *(TypePos + 1) == 0xB6)
    {
        ReadPos = TypePos + 2;
    }
    else if (*TypePos == 0x0F && *(TypePos + 1) == 0xB7)
    {
        ReadPos = TypePos + 2;
    }
    else if (*TypePos == 0x0F && *(TypePos + 1) == 0xBE)
    {
        ReadPos = TypePos + 2;
    }
    else if (*TypePos == 0x0F && *(TypePos + 1) == 0xBF)
    {
        ReadPos = TypePos + 2;
    }
    else if (*TypePos == 0x66)
    {
        ReadPos = TypePos + 2;
    }
    else
    {
        ReadPos = TypePos + 1;
    }

    switch (*ReadPos & 0x38)
    {
    case 0x00: Reg = context.Eax; break;
    case 0x08: Reg = context.Ecx; break;
    case 0x10: Reg = context.Edx; break;
    case 0x18: Reg = context.Ebx; break;
    case 0x20: Reg = context.Esp; break;
    case 0x28: Reg = context.Ebp; break;
    case 0x30: Reg = context.Esi; break;
    case 0x38: Reg = context.Edi; break;
    }

    switch ((*ReadPos & 0xC7))
    {
    case 0: ReadPos += 1; break;
    case 1: ReadPos += 1; break;
    case 2: ReadPos += 1; break;
    case 3: ReadPos += 1; break;
    case 4:
        ReadPos += 1;
        switch ((*ReadPos & 0xC7))
        {
        case 0: ReadPos += 1; break;
        case 1: ReadPos += 1; break;
        case 2: ReadPos += 1; break;
        case 3: ReadPos += 1; break;
        case 6: ReadPos += 1; break;
        case 7: ReadPos += 1; break;
        case 0x80: ReadPos += 1; break;
        default:
            g_Notify->BreakPoint(__FILE__, __LINE__);
        }
        break;
    case 5: ReadPos += 5; break;
    case 6: ReadPos += 1; break;
    case 7: ReadPos += 1; break;
    case 0x40: ReadPos += 2; break;
    case 0x41: ReadPos += 2; break;
    case 0x42: ReadPos += 2; break;
    case 0x43: ReadPos += 2; break;
    case 0x44: ReadPos += 3; break;
    case 0x46: ReadPos += 2; break;
    case 0x47: ReadPos += 2; break;
    case 0x80: ReadPos += 5; break;
    case 0x81: ReadPos += 5; break;
    case 0x82: ReadPos += 5; break;
    case 0x83: ReadPos += 5; break;
    case 0x86: ReadPos += 5; break;
    case 0x87: ReadPos += 5; break;
    default:
        if (HaveDebugger())
        {
            g_Notify->BreakPoint(__FILE__, __LINE__);
        }
        return false;
    }

    if (Reg == nullptr)
    {
        if (HaveDebugger())
        {
            g_Notify->BreakPoint(__FILE__, __LINE__);
        }
        return false;
    }

    switch (*TypePos)
    {
    case 0x0F:
        switch (*(TypePos + 1))
        {
        case 0xB6:
            if (!g_MMU->LB_NonMemory(MemAddress, (uint32_t *)Reg, false))
            {
                if (ShowUnhandledMemory())
                {
                    g_Notify->DisplayError(stdstr_f("Failed to load byte\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
                }
            }
            *context.Eip = (uint32_t)ReadPos;
            return true;
        case 0xB7:
            if (!g_MMU->LH_NonMemory(MemAddress, (uint32_t *)Reg, false))
            {
                if (ShowUnhandledMemory())
                {
                    g_Notify->DisplayError(stdstr_f("Failed to load half word\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
                }
            }
            *context.Eip = (uint32_t)ReadPos;
            return true;
        case 0xBE:
            if (!g_MMU->LB_NonMemory(MemAddress, (uint32_t *)Reg, true))
            {
                if (ShowUnhandledMemory())
                {
                    g_Notify->DisplayError(stdstr_f("Failed to load byte\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
                }
            }
            *context.Eip = (uint32_t)ReadPos;
            return true;
        case 0xBF:
            if (!g_MMU->LH_NonMemory(MemAddress, (uint32_t *)Reg, true))
            {
                if (ShowUnhandledMemory())
                {
                    g_Notify->DisplayError(stdstr_f("Failed to load half word\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
                }
            }
            *context.Eip = (uint32_t)ReadPos;
            return true;
        default:
            if (HaveDebugger())
            {
                g_Notify->BreakPoint(__FILE__, __LINE__);
            }
            return false;
        }
        break;
    case 0x66:
        switch (*(TypePos + 1))
        {
        case 0x8B:
            if (!g_MMU->LH_NonMemory(MemAddress, (uint32_t *)Reg, false))
            {
                if (ShowUnhandledMemory())
                {
                    g_Notify->DisplayError(stdstr_f("Failed to half word\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
                }
            }
            *context.Eip = (uint32_t)ReadPos;
            return true;
        case 0x89:
            if (!g_MMU->SH_NonMemory(MemAddress, *(uint16_t *)Reg))
            {
                if (ShowUnhandledMemory())
                {
                    g_Notify->DisplayError(stdstr_f("Failed to store half word\n\nMIPS address: %08X\nX86 address: %08X", MemAddress,
                        (uint8_t *)*context.Eip).c_str());
                }
            }
            *context.Eip = (uint32_t)ReadPos;
            return true;
        case 0xC7:
            if (Reg != context.Eax)
            {
                if (HaveDebugger())
                {
                    g_Notify->BreakPoint(__FILE__, __LINE__);
                }
                return false;
            }
            if (!g_MMU->SH_NonMemory(MemAddress, *(uint16_t *)ReadPos))
            {
                if (ShowUnhandledMemory())
                {
                    g_Notify->DisplayError(stdstr_f("Failed to store half word\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
                }
            }
            *context.Eip = (uint32_t)(ReadPos + 2);
            return true;
        default:
            if (HaveDebugger())
            {
                g_Notify->BreakPoint(__FILE__, __LINE__);
            }
            return false;
        }
        break;
    case 0x88:
        if (!g_MMU->SB_NonMemory(MemAddress, *(uint8_t *)Reg))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store byte\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
            }
        }
        *context.Eip = (uint32_t)ReadPos;
        return true;
    case 0x8A:
        if (!g_MMU->LB_NonMemory(MemAddress, (uint32_t *)Reg, false))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to load byte\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
            }
        }
        *context.Eip = (uint32_t)ReadPos;
        return true;
    case 0x8B:
        if (!g_MMU->LW_NonMemory(MemAddress, (uint32_t *)Reg))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to load word\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
            }
        }
        *context.Eip = (uint32_t)ReadPos;
        return true;
    case 0x89:
        if (!g_MMU->SW_NonMemory(MemAddress, *(uint32_t *)Reg))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store word\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
            }
        }
        *context.Eip = (uint32_t)ReadPos;
        return true;
    case 0xC6:
        if (Reg != context.Eax)
        {
            if (HaveDebugger())
            {
                g_Notify->BreakPoint(__FILE__, __LINE__);
            }
            return false;
        }
        if (!g_MMU->SB_NonMemory(MemAddress, *(uint8_t *)ReadPos))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store byte\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
            }
        }
        *context.Eip = (uint32_t)(ReadPos + 1);
        return true;
    case 0xC7:
        if (Reg != context.Eax)
        {
            if (HaveDebugger())
            {
                g_Notify->BreakPoint(__FILE__, __LINE__);
            }
            return false;
        }
        if (!g_MMU->SW_NonMemory(MemAddress, *(uint32_t *)ReadPos))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store word\n\nMIPS address: %08X\nX86 address: %08X", MemAddress, (uint8_t *)*context.Eip).c_str());
            }
        }
        *context.Eip = (uint32_t)(ReadPos + 4);
        return true;
    }
    if (HaveDebugger())
    {
        g_Notify->BreakPoint(__FILE__, __LINE__);
    }
    return false;
}
#endif

#if defined(_M_X64)

#include <3rdParty/distorm/distorm.h>
#include <3rdParty/distorm/mnemonics.h>

static size_t VectorStoreSize(const _DInst& inst)
{
    switch (inst.opcode)
    {
    case I_MOVAPS: case I_MOVAPD: case I_MOVUPS: case I_MOVUPD:
    case I_MOVDQA: case I_MOVDQU: case I_MOVNTDQ: case I_MOVNTPS: case I_MOVNTPD:
    case I_MOVSS: case I_MOVSD: case I_MOVLPS: case I_MOVLPD: case I_MOVHPS: case I_MOVHPD:
    case I_MOVQ: case I_MOVD: case I_MOVNTQ: case I_MOVNTI:
    case I_VMOVAPS: case I_VMOVAPD: case I_VMOVUPS: case I_VMOVUPD:
    case I_VMOVDQA: case I_VMOVDQU: case I_VMOVNTDQ: case I_VMOVNTPS: case I_VMOVNTPD:
    case I_VMOVSS: case I_VMOVSD: case I_VMOVLPS: case I_VMOVLPD: case I_VMOVHPS: case I_VMOVHPD:
    case I_VMOVQ: case I_VMOVD:
    case I_VMASKMOVPS: case I_VMASKMOVPD: case I_VMASKMOVDQU: case I_MASKMOVDQU: case I_MASKMOVQ:
    case I_PEXTRB: case I_PEXTRW: case I_PEXTRD: case I_PEXTRQ:
    case I_VPEXTRB: case I_VPEXTRW: case I_VPEXTRD: case I_VPEXTRQ:
    case I_EXTRACTPS: case I_VEXTRACTPS: case I_VEXTRACTF128:
    case I_STMXCSR: case I_VSTMXCSR:
        break;
    default:
        return 0;
    }

    if (inst.opcode == I_MASKMOVDQU || inst.opcode == I_VMASKMOVDQU)
    {
        return 16;
    }
    if (inst.opcode == I_MASKMOVQ)
    {
        return 8;
    }

    const _Operand& dst = inst.ops[0];
    if (dst.type != O_SMEM && dst.type != O_MEM && dst.type != O_DISP)
    {
        return 0;
    }
    return dst.size ? dst.size / 8 : 32;
}

bool CMipsMemoryVM::LocateAMD64Register(const AMD64_CONTEXT & context, uint8_t index, uint64_t *& slot, unsigned & bits, unsigned & shift)
{
    uint64_t * gpr[16] = {
        context.Rax, context.Rcx, context.Rdx, context.Rbx, context.Rsp, context.Rbp, context.Rsi, context.Rdi,
        context.R8, context.R9, context.R10, context.R11, context.R12, context.R13, context.R14, context.R15
    };

    uint8_t number;
    shift = 0;
    if (index >= R_RAX && index <= R_R15)
    {
        number = index - R_RAX;
        bits = 64;
    }
    else if (index >= R_EAX && index <= R_R15D)
    {
        number = index - R_EAX;
        bits = 32;
    }
    else if (index >= R_AX && index <= R_R15W)
    {
        number = index - R_AX;
        bits = 16;
    }
    else if (index >= R_AL && index <= R_BL)
    {
        number = index - R_AL;
        bits = 8;
    }
    else if (index >= R_AH && index <= R_BH)
    {
        number = index - R_AH;
        bits = 8;
        shift = 8;
    }
    else if (index >= R_R8B && index <= R_R15B)
    {
        number = 8 + (index - R_R8B);
        bits = 8;
    }
    else if (index >= R_SPL && index <= R_DIL)
    {
        number = 4 + (index - R_SPL);
        bits = 8;
    }
    else
    {
        return false;
    }

    slot = gpr[number];
    return slot != nullptr;
}

bool CMipsMemoryVM::ReadAMD64Register(const AMD64_CONTEXT & context, uint8_t index, uint64_t & value)
{
    if (index >= R_XMM0 && index <= R_XMM15)
    {
        memcpy(&value, context.Xmm[index - R_XMM0], sizeof(value));
        return true;
    }

    uint64_t * slot;
    unsigned bits, shift;
    if (!LocateAMD64Register(context, index, slot, bits, shift))
    {
        return false;
    }
    value = (*slot >> shift) & (bits == 64 ? ~0ULL : ((1ULL << bits) - 1));
    return true;
}

bool CMipsMemoryVM::WriteAMD64Register(const AMD64_CONTEXT & context, uint8_t index, uint64_t value)
{
    // Scalar loads clear the rest of the register
    if (index >= R_XMM0 && index <= R_XMM15)
    {
        uint8_t * xmm = context.Xmm[index - R_XMM0];
        memset(xmm, 0, 16);
        memcpy(xmm, &value, sizeof(value));
        return true;
    }

    uint64_t * slot;
    unsigned bits, shift;
    if (!LocateAMD64Register(context, index, slot, bits, shift))
    {
        return false;
    }
    if (slot == context.Rsp)
    {
        return false;
    }

    switch (bits)
    {
    case 64:
        *slot = value;
        break;
    case 32:
        *slot = (uint32_t)value;
        break;
    default:
        {
            uint64_t mask = ((1ULL << bits) - 1) << shift;
            *slot = (*slot & ~mask) | ((value << shift) & mask);
        }
        break;
    }
    return true;
}

bool CMipsMemoryVM::FilterAMD64Exception(uint64_t MemAddress, AMD64_CONTEXT& context)
{
    WriteTrace(TraceExceptionHandler, TraceVerbose, "MemAddress: %X", MemAddress);

    if (g_MMU == nullptr)
    {
        WriteTrace(TraceExceptionHandler, TraceError, "g_MMU == nullptr");
        g_Notify->BreakPoint(__FILE__, __LINE__);
        return false;
    }

    if ((int64_t)(MemAddress) < 0 || MemAddress > 0x1FFFFFFF)
    {
        WriteTrace(TraceExceptionHandler, TraceError, "Invalid memory address: %X", MemAddress);
        if (HaveDebugger()) { g_Notify->BreakPoint(__FILE__, __LINE__); }
        return false;
    }

    uint8_t* TypePos = (uint8_t*)*(context.Rip);
    WriteTrace(TraceExceptionHandler, TraceVerbose, "TypePos[0] = %02X TypePos[1] = %02X", TypePos[0], TypePos[2]);

    _CodeInfo ci = {};
    ci.code = TypePos;
    ci.codeLen = 1000;
    ci.codeOffset = *context.Rip;
    ci.dt = Decode64Bits;
    _DInst inst = {};
    unsigned int decodedCount = 0;

    _DecodeResult err = distorm_decompose(&ci, &inst, 1, &decodedCount);
    if (1 != decodedCount)
    {
        if (HaveDebugger()) { g_Notify->BreakPoint(__FILE__, __LINE__); }
        return false;
    }

    // Only protected memory can be written after a retry, a hardware register would fault forever
    const bool backedByMemory = MemAddress < g_MMU->RdramSize() || (MemAddress >= 0x04000000 && MemAddress < 0x04002000);
    size_t storeSize = VectorStoreSize(inst);
    if (storeSize != 0 && backedByMemory)
    {
        for (uint64_t page = (MemAddress & ~(uint64_t)(HostPageSize - 1)); page < MemAddress + storeSize; page += HostPageSize)
        {
            g_Recompiler->ClearRecompCode_Phys((uint32_t)page, HostPageSize, CRecompiler::Remove_ProtectedMem);
        }
        return true;
    }

    // mov [mem], reg / mov [mem], imm / movss [mem], xmm
    if ((I_MOV == inst.opcode || I_MOVSS == inst.opcode)
     && inst.opsNo >= 2
     && (inst.ops[0].type == O_SMEM || inst.ops[0].type == O_MEM || inst.ops[0].type == O_DISP))
    {
        uint64_t value;
        if (inst.ops[1].type == O_REG)
        {
            if (!ReadAMD64Register(context, inst.ops[1].index, value))
            {
                if (HaveDebugger()) { g_Notify->BreakPoint(__FILE__, __LINE__); }
                return false;
            }
        }
        else if (inst.ops[1].type == O_IMM)
        {
            value = inst.imm.qword;
        }
        else
        {
            if (HaveDebugger()) { g_Notify->BreakPoint(__FILE__, __LINE__); }
            return false;
        }

        uint64_t storeSize = inst.ops[0].size / 8;
        if (g_Recompiler)
        {
            for (uint64_t page = (MemAddress & ~(uint64_t)(HostPageSize - 1)); page < MemAddress + storeSize; page += HostPageSize)
            {
                // TODO: maybe drop
                if (page >= g_MMU->RdramSize())
                {
                    break;
                }
                g_Recompiler->ClearRecompCode_Phys((uint32_t)page, HostPageSize, CRecompiler::Remove_ProtectedMem);
            }
        }

        bool stored;
        switch (inst.ops[0].size)
        {
        case 8:
            stored = g_MMU->SB_NonMemory((uint32_t)MemAddress, (uint8_t)value);
            break;
        case 16:
            stored = g_MMU->SH_NonMemory((uint32_t)MemAddress, (uint16_t)value);
            break;
        case 32:
            stored = g_MMU->SW_NonMemory((uint32_t)MemAddress, (uint32_t)value);
            break;
        case 64:
            stored = g_MMU->SW_NonMemory((uint32_t)MemAddress     , (uint32_t)value)
                  && g_MMU->SW_NonMemory((uint32_t)MemAddress + 4, (uint32_t)(value >> 32));
            break;
        default:
            if (HaveDebugger()) { g_Notify->BreakPoint(__FILE__, __LINE__); }
            return false;
        }

        if (!stored && ShowUnhandledMemory())
        {
            g_Notify->DisplayError(stdstr_f("Failed to store\n\nMIPS address: %08X\nX86 address: %08X", (uint32_t)MemAddress, (uint8_t*)*context.Rip).c_str());
        }

        *context.Rip = *context.Rip + inst.size;
        return true;
    }

    // [rep] movs / stos, remediate by undropping page
    if ((I_MOVS == inst.opcode || I_STOS == inst.opcode) && inst.opsNo >= 1 &&
        inst.ops[0].type == O_SMEM && inst.ops[0].index == R_RDI)
    {
        uint64_t elementSize = inst.ops[0].size / 8;
        uint64_t count = (inst.flags & (FLAG_REP | FLAG_REPNZ)) ? *context.Rcx : 1;
        uint64_t start = *context.Rdi - (uint64_t)g_MMU->m_RDRAM;
        uint64_t rdramSize = g_MMU->RdramSize();

        if (g_Recompiler == nullptr || elementSize == 0 || count > rdramSize || start >= rdramSize || start + count * elementSize > rdramSize)
        {
            if (HaveDebugger()) { g_Notify->BreakPoint(__FILE__, __LINE__); }
            return false;
        }

        for (uint64_t page = (start & ~(uint64_t)(HostPageSize - 1)); page < start + count * elementSize; page += HostPageSize)
        {
            g_Recompiler->ClearRecompCode_Phys((uint32_t)page, HostPageSize, CRecompiler::Remove_ProtectedMem);
        }
        return true;
    }

    // mov reg, [mem] / movzx reg, [mem] / movsx reg, [mem] / movsxd reg, [mem] / movss xmm, [mem]
    bool signExtended = I_MOVSX == inst.opcode || I_MOVSXD == inst.opcode;
    if ((I_MOV == inst.opcode || I_MOVZX == inst.opcode || I_MOVSS == inst.opcode || signExtended)
     && inst.opsNo >= 2 && inst.ops[0].type == O_REG
     && (inst.ops[1].type == O_SMEM || inst.ops[1].type == O_MEM || inst.ops[1].type == O_DISP))
    {
        // The access width is the one of the memory operand, which differs from the register for movzx/movsx
        uint32_t reg = 0, regHigh = 0;
        bool loaded;
        switch (inst.ops[1].size)
        {
        case 8:
            loaded = g_MMU->LB_NonMemory((uint32_t)MemAddress, &reg, signExtended);
            break;
        case 16:
            loaded = g_MMU->LH_NonMemory((uint32_t)MemAddress, &reg, signExtended);
            break;
        case 32:
            loaded = g_MMU->LW_NonMemory((uint32_t)MemAddress, &reg);
            break;
        case 64:
            loaded = g_MMU->LW_NonMemory((uint32_t)MemAddress, &reg)
                  && g_MMU->LW_NonMemory((uint32_t)MemAddress + 4, &regHigh);
            break;
        default:
            if (HaveDebugger()) { g_Notify->BreakPoint(__FILE__, __LINE__); }
            return false;
        }

        if (!loaded && ShowUnhandledMemory())
        {
            g_Notify->DisplayError(stdstr_f("Failed to load\n\nMIPS address: %08X\nX86 address: %08X", (uint32_t)MemAddress, (uint8_t*)*context.Rip).c_str());
        }

        uint64_t value = reg;
        if (inst.ops[1].size == 64)
        {
            value |= (uint64_t)regHigh << 32;
        }
        else if (signExtended)
        {
            // The helpers sign extend to 32 bits, a 64-bit destination needs the rest
            switch (inst.ops[1].size)
            {
            case 8:  value = (uint64_t)(int64_t)(int8_t)reg; break;
            case 16: value = (uint64_t)(int64_t)(int16_t)reg; break;
            case 32: value = (uint64_t)(int64_t)(int32_t)reg; break;
            }
        }

        if (!WriteAMD64Register(context, inst.ops[0].index, value))
        {
            if (HaveDebugger()) { g_Notify->BreakPoint(__FILE__, __LINE__); }
            return false;
        }

        *context.Rip = *context.Rip + inst.size;
        return true;
    }

    if (HaveDebugger()) { g_Notify->BreakPoint(__FILE__, __LINE__); }
    return false;
}
#endif

#ifdef __arm__
void CMipsMemoryVM::DumpArmExceptionInfo(uint32_t MemAddress, mcontext_t & context)
{
    ArmThumbOpcode * OpCode = (ArmThumbOpcode *)context.arm_pc;
    Arm32Opcode * OpCode32 = (Arm32Opcode *)context.arm_pc;
    WriteTrace(TraceExceptionHandler, TraceError, "Program counter 0x%lx", g_Reg->m_PROGRAM_COUNTER);
    for (int i = 0, n = (sizeof(g_BaseSystem->m_LastSuccessSyncPC) / sizeof(g_BaseSystem->m_LastSuccessSyncPC[0])); i < n; i++)
    {
        WriteTrace(TraceExceptionHandler, TraceError, "m_LastSuccessSyncPC[%d] = 0x%lx", i, g_BaseSystem->m_LastSuccessSyncPC[i]);
    }
    WriteTrace(TraceExceptionHandler, TraceError, "MemAddress = 0x%lx", MemAddress);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r0 = 0x%lx", context.arm_r0);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r1 = 0x%lx", context.arm_r1);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r2 = 0x%lx", context.arm_r2);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r3 = 0x%lx", context.arm_r3);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r4 = 0x%lx", context.arm_r4);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r5 = 0x%lx", context.arm_r5);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r6 = 0x%lx", context.arm_r6);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r7 = 0x%lx", context.arm_r7);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r8 = 0x%lx", context.arm_r8);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r9 = 0x%lx", context.arm_r9);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_r10 = 0x%lx", context.arm_r10);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_fp = 0x%lx", context.arm_fp);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_ip = 0x%lx", context.arm_ip);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_sp = 0x%lx", context.arm_sp);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_lr = 0x%lx", context.arm_lr);
    WriteTrace(TraceExceptionHandler, TraceError, "uc->uc_mcontext.arm_pc = 0x%lx", context.arm_pc);

    uint8_t * TypePos = (uint8_t *)context.arm_pc;
    WriteTrace(TraceExceptionHandler, TraceError, "TypePos: %02X %02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0], TypePos[1], TypePos[2], TypePos[3], TypePos[4], TypePos[5], TypePos[6], TypePos[7], TypePos[8]);

    TypePos = (uint8_t *)context.arm_pc - 0x40;
    WriteTrace(TraceExceptionHandler, TraceError, "code:");
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x00], TypePos[0x01], TypePos[0x02], TypePos[0x03], TypePos[0x04], TypePos[0x05], TypePos[0x06], TypePos[0x07]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x08], TypePos[0x09], TypePos[0x0A], TypePos[0x0B], TypePos[0x0C], TypePos[0x0D], TypePos[0x0E], TypePos[0x0F]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x10], TypePos[0x11], TypePos[0x12], TypePos[0x13], TypePos[0x14], TypePos[0x15], TypePos[0x16], TypePos[0x17]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x18], TypePos[0x19], TypePos[0x1A], TypePos[0x1B], TypePos[0x1C], TypePos[0x1D], TypePos[0x1E], TypePos[0x1F]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x20], TypePos[0x21], TypePos[0x22], TypePos[0x23], TypePos[0x24], TypePos[0x25], TypePos[0x26], TypePos[0x27]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x28], TypePos[0x29], TypePos[0x2A], TypePos[0x2B], TypePos[0x2C], TypePos[0x2D], TypePos[0x2E], TypePos[0x2F]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x30], TypePos[0x31], TypePos[0x32], TypePos[0x33], TypePos[0x34], TypePos[0x35], TypePos[0x36], TypePos[0x37]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x38], TypePos[0x39], TypePos[0x3A], TypePos[0x3B], TypePos[0x3C], TypePos[0x3D], TypePos[0x3E], TypePos[0x3F]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x40], TypePos[0x41], TypePos[0x42], TypePos[0x43], TypePos[0x44], TypePos[0x45], TypePos[0x46], TypePos[0x47]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x48], TypePos[0x49], TypePos[0x4A], TypePos[0x4B], TypePos[0x4C], TypePos[0x4D], TypePos[0x4E], TypePos[0x4F]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x50], TypePos[0x51], TypePos[0x52], TypePos[0x53], TypePos[0x54], TypePos[0x55], TypePos[0x56], TypePos[0x57]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x58], TypePos[0x59], TypePos[0x5A], TypePos[0x5B], TypePos[0x5C], TypePos[0x5D], TypePos[0x5E], TypePos[0x5F]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x60], TypePos[0x61], TypePos[0x62], TypePos[0x63], TypePos[0x64], TypePos[0x65], TypePos[0x66], TypePos[0x67]);
    WriteTrace(TraceExceptionHandler, TraceError, "%02X %02X %02X %02X %02X %02X %02X %02X", TypePos[0x68], TypePos[0x69], TypePos[0x6A], TypePos[0x6B], TypePos[0x6C], TypePos[0x6D], TypePos[0x6E], TypePos[0x6F]);

    WriteTrace(TraceExceptionHandler, TraceError, "OpCode.Hex: %X", OpCode->Hex);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode.opcode: %X", OpCode->Reg.opcode);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode.rm: %X", OpCode->Reg.rm);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode.rn: %X", OpCode->Reg.rn);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode.rt: %X", OpCode->Reg.rt);

    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32.Hex: %X", OpCode32->Hex);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32->uint16.opcode: %X", OpCode32->uint16.opcode);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32->uint16.rm: %X", OpCode32->uint16.rm);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32->uint16.rn: %X", OpCode32->uint16.rn);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32->uint16.rt: %X", OpCode32->uint16.rt);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32->uint16.imm2: %X", OpCode32->uint16.imm2);

    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32->uint32.opcode: %X", OpCode32->uint32.opcode);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32->uint32.rn: %X", OpCode32->uint32.rn);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32->uint32.rt: %X", OpCode32->uint32.rt);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32->uint32.opcode2: %X", OpCode32->uint32.opcode2);
    WriteTrace(TraceExceptionHandler, TraceError, "OpCode32->uint32.rm: %X", OpCode32->uint32.rm);

    for (int count = 0; count < 32; count++)
    {
        WriteTrace(TraceExceptionHandler, TraceError, "GPR[%s] 0x%08X%08X", CRegName::GPR[count], g_Reg->m_GPR[count].W[1], g_Reg->m_GPR[count].W[0]);
    }
    Flush_Recompiler_Log();
    TraceFlushLog();
}

bool CMipsMemoryVM::FilterArmException(uint32_t MemAddress, mcontext_t & context)
{
    if ((int32_t)(MemAddress) < 0 || MemAddress > 0x1FFFFFFF)
    {
        WriteTrace(TraceExceptionHandler, TraceError, "Invalid memory address: %X", MemAddress);
        DumpArmExceptionInfo(MemAddress, context);
        g_Notify->BreakPoint(__FILE__, __LINE__);
        return false;
    }

    uint32_t * ArmRegisters[16] =
    {
        (uint32_t*)&context.arm_r0, (uint32_t*)&context.arm_r1, (uint32_t*)&context.arm_r2, (uint32_t*)&context.arm_r3,
        (uint32_t*)&context.arm_r4, (uint32_t*)&context.arm_r5, (uint32_t*)&context.arm_r6, (uint32_t*)&context.arm_r7,
        (uint32_t*)&context.arm_r8, (uint32_t*)&context.arm_r9, (uint32_t*)&context.arm_r10,(uint32_t*)&context.arm_fp,
        (uint32_t*)&context.arm_ip, (uint32_t*)&context.arm_sp, (uint32_t*)&context.arm_lr, (uint32_t*)&context.arm_pc,
    };

    ArmThumbOpcode * OpCode = (ArmThumbOpcode *)context.arm_pc;
    Arm32Opcode * OpCode32 = (Arm32Opcode *)context.arm_pc;
    if (OpCode->Reg.opcode == ArmLDR_Reg)
    {
        if (!g_MMU->LW_NonMemory(MemAddress, ArmRegisters[OpCode->Reg.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to load word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 2;
        return true;
    }
    if (OpCode->Reg.opcode == ArmSTR_Reg)
    {
        if (!g_MMU->SW_NonMemory(MemAddress, *ArmRegisters[OpCode->Reg.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 2;
        return true;
    }

    if (OpCode32->imm2.opcode == 0xF84 && OpCode32->imm2.Opcode2 == 0)
    {
        // 42 f8 03 c0 str.w	ip, [r2, r3]
        if (!g_MMU->SW_NonMemory(MemAddress, *ArmRegisters[OpCode32->imm2.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode32->imm12.opcode == 0xF8C)
    {
        // c9 f8 00 b0 str.w	r11, [r9]
        if (!g_MMU->SW_NonMemory(MemAddress, *ArmRegisters[OpCode32->imm2.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode32->imm12.opcode == 0xF8D)
    {
        // dc f8 70 70 ldr.w	r7, [ip, #112]
        if (!g_MMU->LW_NonMemory(MemAddress, ArmRegisters[OpCode32->imm12.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to load word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode32->reg_cond_imm5.opcode == 3 && OpCode32->reg_cond_imm5.opcode1 == 0 && OpCode32->reg_cond_imm5.opcode2 == 0 && OpCode32->reg_cond_imm5.opcode3 == 0)
    {
        // 17847001 	strne	r7, [r4, r1]
        // e789300c 	str	r3, [r9, ip]
        if (!g_MMU->SW_NonMemory(MemAddress, *ArmRegisters[OpCode32->reg_cond_imm5.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode->Reg.opcode == 0x2A) // STRB
    {
        if (!g_MMU->SB_NonMemory(MemAddress, *ArmRegisters[OpCode->Reg.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store byte\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 2;
        return true;
    }

    if (OpCode32->reg_cond_imm5.opcode == 3 && OpCode32->reg_cond_imm5.opcode1 == 1 && OpCode32->reg_cond_imm5.opcode2 == 0 && OpCode32->reg_cond_imm5.opcode3 == 0)
    {
        // 17c32001 	strbne	r2, [r3, r1]
        if (!g_MMU->SB_NonMemory(MemAddress, *ArmRegisters[OpCode32->reg_cond_imm5.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store byte\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode32->reg_cond_imm8.opcode == 0 && OpCode32->reg_cond_imm8.opcode1 == 1 && OpCode32->reg_cond_imm8.opcode2 == 0 && OpCode32->reg_cond_imm8.opcode3 == 0xB)
    {
        // 11c020b0 	strhne	r2, [r0]
        if (!g_MMU->SH_NonMemory(MemAddress, *ArmRegisters[OpCode32->reg_cond_imm8.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store half word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode->Imm5.opcode == 0x10)
    {
        // 00 80 strh	r0, [r0, #0]
        if (!g_MMU->SH_NonMemory(MemAddress, *ArmRegisters[OpCode->Imm5.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store half word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 2;
        return true;
    }

    if (OpCode->Reg.opcode == 0x29)
    {
        // 14 52 strh	r4, [r2, r0]
        if (!g_MMU->SH_NonMemory(MemAddress, *ArmRegisters[OpCode->Reg.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store half word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 2;
        return true;
    }

    if (OpCode->Imm5.opcode == 0xC)
    {
        // 2e 60 str	r6, [r5, #0]
        if (!g_MMU->SW_NonMemory(MemAddress, *ArmRegisters[OpCode->Imm5.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 2;
        return true;
    }

    if (OpCode->Imm5.opcode == 0xD)
    {
        // 3F 68 ldr	r7, [r7, #0]
        if (!g_MMU->LW_NonMemory(MemAddress, ArmRegisters[OpCode->Imm5.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to load word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 2;
        return true;
    }

    if (OpCode->Imm5.opcode == 0xE)
    {
        // b8 70 strb	r0, [r7, #2]
        if (!g_MMU->SB_NonMemory(MemAddress, *ArmRegisters[OpCode->Imm5.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store byte\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 2;
        return true;
    }

    if (OpCode32->reg_cond.opcode == 0 && OpCode32->reg_cond.opcode1 == 0 && OpCode32->reg_cond.opcode2 == 0 && OpCode32->reg_cond.opcode3 == 0xB)
    {
        // 118320b1 	strhne	r2, [r3, r1]
        if (!g_MMU->SH_NonMemory(MemAddress, *ArmRegisters[OpCode32->reg_cond.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store half word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode32->reg_cond_imm12.opcode == 2 && OpCode32->reg_cond_imm12.opcode1 == 0 && OpCode32->reg_cond_imm12.opcode2 == 0)
    {
        // e48a1004 	str	r1, [sl], #4
        if (!g_MMU->SW_NonMemory(MemAddress, *ArmRegisters[OpCode32->reg_cond_imm12.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to store word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode32->uint16.opcode == ArmLDRH_W)
    {
        // f833 c001 ldrh.w	ip, [r3, r1]
        if (!g_MMU->LH_NonMemory(MemAddress, ArmRegisters[OpCode32->uint16.rt], false))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to load half word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode32->uint32.opcode == ArmLDRH_Reg && OpCode32->uint32.opcode2 == 0xB)
    {
        // e19a20b2 ldrh	r2, [sl, r2]
        if (!g_MMU->LH_NonMemory(MemAddress, ArmRegisters[OpCode32->uint32.rt], false))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to load half word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode32->reg_cond.opcode == 0 && OpCode32->reg_cond.opcode1 == 0 && OpCode32->reg_cond.opcode2 == 1 && OpCode32->reg_cond.opcode3 == 0xB)
    {
        // 119330b1 	ldrhne	r3, [r3, r1]
		// 11d000b0  ldrhne  r0, [r0]
        if (!g_MMU->LH_NonMemory(MemAddress, ArmRegisters[OpCode32->reg_cond.rt], false))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to load half word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode32->reg_cond_imm5.opcode == 3 && OpCode32->reg_cond_imm5.opcode1 == 0 && OpCode32->reg_cond_imm5.opcode2 == 1 && OpCode32->reg_cond_imm5.opcode3 == 0)
    {
        // 1790a001 	ldrne	sl, [r0, r1]
        if (!g_MMU->LW_NonMemory(MemAddress, ArmRegisters[OpCode32->reg_cond_imm5.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to load word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    if (OpCode32->imm2.opcode == 0xF85 && OpCode32->imm2.Opcode2 == 0)
    {
        // 52 f8 21 30 ldr.w	r3, [r2, r1, lsl #2]
        if (!g_MMU->LW_NonMemory(MemAddress, ArmRegisters[OpCode32->imm2.rt]))
        {
            if (ShowUnhandledMemory())
            {
                g_Notify->DisplayError(stdstr_f("Failed to load word\n\nMIPS address: %08X\nPC address: %08X", MemAddress, context.arm_pc).c_str());
            }
        }
        context.arm_pc = context.arm_pc + 4;
        return true;
    }

    DumpArmExceptionInfo(MemAddress, context);
    return false;
}
#endif

#if !defined(_WIN32) && !defined(DOWS)
bool CMipsMemoryVM::SetupSegvHandler(void)
{
    struct sigaction sig_act;
    memset(&sig_act, 0, sizeof(sig_act));
    sigemptyset(&sig_act.sa_mask);
    sig_act.sa_flags = SA_SIGINFO | SA_RESTART;
    sig_act.sa_sigaction = segv_handler;
    return sigaction(SIGSEGV, &sig_act, nullptr) == 0;
}

void CMipsMemoryVM::segv_handler(int signal, siginfo_t *siginfo, void *sigcontext)
{
    ucontext_t *ucontext = (ucontext_t*)sigcontext;

    WriteTrace(TraceExceptionHandler, TraceNotice, "Segmentation fault!");
    WriteTrace(TraceExceptionHandler, TraceNotice, "info.si_signo = %d", signal);
    WriteTrace(TraceExceptionHandler, TraceNotice, "info.si_errno = %d", siginfo->si_errno);
    WriteTrace(TraceExceptionHandler, TraceNotice, "info.si_code  = %d", siginfo->si_code);
    WriteTrace(TraceExceptionHandler, TraceNotice, "info.si_addr  = %p", siginfo->si_addr);

    WriteTrace(TraceExceptionHandler, TraceNotice, "%s: si_addr: %p", __FUNCTION__, siginfo->si_addr);

    uint32_t MemAddress = (char *)siginfo->si_addr - (char *)g_MMU->Rdram();
    WriteTrace(TraceExceptionHandler, TraceNotice, "MemAddress = %X", MemAddress);
#ifdef __i386__
    for (int i = 0; i < NGREG; i++)
    {
        WriteTrace(TraceExceptionHandler, TraceNotice, "reg[%02d] = 0x%08x", i, ucontext->uc_mcontext.gregs[i]);
    }
    WriteTrace(TraceExceptionHandler, TraceNotice, "REG_EIP  = %X", ucontext->uc_mcontext.gregs[REG_EIP]);

    WriteTrace(TraceExceptionHandler, TraceNotice, "Data:");
    for (uint8_t * TypePos = (uint8_t *)ucontext->uc_mcontext.gregs[REG_EIP] - 0x200; TypePos < (uint8_t *)ucontext->uc_mcontext.gregs[REG_EIP] + 0x30; TypePos += 8)
    {
        WriteTrace(TraceExceptionHandler, TraceNotice, "%X: %02X %02X %02X %02X %02X %02X %02X %02X", (uint32_t)TypePos, TypePos[0], TypePos[1], TypePos[2], TypePos[3], TypePos[4], TypePos[5], TypePos[6], TypePos[7]);
    }

    X86_CONTEXT context;
    context.Edi = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_EDI];
    context.Esi = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_ESI];
    context.Ebx = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_EBX];
    context.Edx = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_EDX];
    context.Ecx = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_ECX];
    context.Eax = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_EAX];
    context.Eip = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_EIP];
    context.Esp = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_ESP];
    context.Ebp = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_EBP];

    if (FilterX86Exception(MemAddress, context))
    {
        WriteTrace(TraceExceptionHandler, TraceNotice, "Success!");
        WriteTrace(TraceExceptionHandler, TraceNotice, "REG_EIP  = %X", ucontext->uc_mcontext.gregs[REG_EIP]);
        return;
    }
#elif defined(DOWS) && defined(__x86_64__)
    if ((ucontext->uc_mcontext.gregs[REG_CSGSFS] & 0xFFFF) == 0x23)
    {
        X86_CONTEXT context;
        context.Edi = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_RDI];
        context.Esi = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_RSI];
        context.Ebx = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_RBX];
        context.Edx = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_RDX];
        context.Ecx = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_RCX];
        context.Eax = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_RAX];
        context.Eip = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_RIP];
        context.Esp = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_RSP];
        context.Ebp = (uint32_t*)&ucontext->uc_mcontext.gregs[REG_RBP];

        if (FilterX86Exception(MemAddress, context))
        {
            WriteTrace(TraceExceptionHandler, TraceNotice, "Success!");
            return;
        }
    }
#elif defined(__arm__)
    if (FilterArmException(MemAddress, ucontext->uc_mcontext))
    {
        WriteTrace(TraceExceptionHandler, TraceNotice, "Success!");
        return;
    }
#endif
    WriteTrace(TraceExceptionHandler, TraceError, "Failed! Quitting now...");
    exit(0); // Can't return to main, this is where the segmentation fault occurred
}

#else
#if defined(_M_X64)
template <typename Context>
static void FillAMD64VectorContext(Context & context, PCONTEXT record)
{
    for (int i = 0; i < 16; i++)
    {
        context.Xmm[i] = (uint8_t *)&record->FltSave.XmmRegisters[i];
    }
}
#endif

int32_t CMipsMemoryVM::MemoryFilter(uint32_t dwExptCode, void * lpExceptionPointer)
{
#if (defined(_M_IX86) || defined(_M_X64)) && defined(_WIN32)
    if (dwExptCode != EXCEPTION_ACCESS_VIOLATION || g_MMU == nullptr)
    {
        if (HaveDebugger())
        {
            g_Notify->BreakPoint(__FILE__, __LINE__);
        }
    }

    // Convert the pointer since we are not having win32 structures in headers
    LPEXCEPTION_POINTERS lpEP = (LPEXCEPTION_POINTERS)lpExceptionPointer;
    uintptr_t MemAddress = lpEP->ExceptionRecord->ExceptionInformation[1] - (uintptr_t)g_MMU->Rdram();

    // TODO: use FaultRedirect for SLJIT like DOWS does, each hardware register access is an exception here
#ifdef _M_X64
    AMD64_CONTEXT context;
    context.Rdi = (uint64_t*)&lpEP->ContextRecord->Rdi;
    context.Rsi = (uint64_t*)&lpEP->ContextRecord->Rsi;
    context.Rbx = (uint64_t*)&lpEP->ContextRecord->Rbx;
    context.Rdx = (uint64_t*)&lpEP->ContextRecord->Rdx;
    context.Rcx = (uint64_t*)&lpEP->ContextRecord->Rcx;
    context.Rax = (uint64_t*)&lpEP->ContextRecord->Rax;
    context.Rip = (uint64_t*)&lpEP->ContextRecord->Rip;
    context.Rsp = (uint64_t*)&lpEP->ContextRecord->Rsp;
    context.Rbp = (uint64_t*)&lpEP->ContextRecord->Rbp;

    context.R8 = (uint64_t*)&lpEP->ContextRecord->R8;
    context.R9 = (uint64_t*)&lpEP->ContextRecord->R9;
    context.R10 = (uint64_t*)&lpEP->ContextRecord->R10;
    context.R11 = (uint64_t*)&lpEP->ContextRecord->R11;
    context.R12 = (uint64_t*)&lpEP->ContextRecord->R12;
    context.R13 = (uint64_t*)&lpEP->ContextRecord->R13;
    context.R14 = (uint64_t*)&lpEP->ContextRecord->R14;
    context.R15 = (uint64_t*)&lpEP->ContextRecord->R15;
    FillAMD64VectorContext(context, lpEP->ContextRecord);
    if (FilterAMD64Exception(MemAddress, context))
#else
    X86_CONTEXT context;
    context.Edi = (uint32_t*)&lpEP->ContextRecord->Edi;
    context.Esi = (uint32_t*)&lpEP->ContextRecord->Esi;
    context.Ebx = (uint32_t*)&lpEP->ContextRecord->Ebx;
    context.Edx = (uint32_t*)&lpEP->ContextRecord->Edx;
    context.Ecx = (uint32_t*)&lpEP->ContextRecord->Ecx;
    context.Eax = (uint32_t*)&lpEP->ContextRecord->Eax;
    context.Eip = (uint32_t*)&lpEP->ContextRecord->Eip;
    context.Esp = (uint32_t*)&lpEP->ContextRecord->Esp;
    context.Ebp = (uint32_t*)&lpEP->ContextRecord->Ebp;

    if (FilterX86Exception(MemAddress, context))
#endif
    {
        WriteTrace(TraceExceptionHandler, TraceNotice, "Success!");
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_EXECUTE_HANDLER;
#elif defined(DOWS)
    if (dwExptCode != EXCEPTION_ACCESS_VIOLATION || g_MMU == nullptr)
    {
        if (HaveDebugger())
        {
            g_Notify->BreakPoint(__FILE__, __LINE__);
        }
    }

    // Convert the pointer since we are not having win32 structures in headers
    LPEXCEPTION_POINTERS lpEP = (LPEXCEPTION_POINTERS)lpExceptionPointer;
    uintptr_t MemAddress = lpEP->ExceptionRecord->ExceptionInformation[1] - (uintptr_t)g_MMU->Rdram();

#ifdef LUNA_SLJIT
#ifdef _M_ARM64
    auto & ProgramCounter = lpEP->ContextRecord->Pc;
#else
    auto & ProgramCounter = lpEP->ContextRecord->Rip;
#endif
    const uint8_t * Rip = (const uint8_t *)ProgramCounter;
    if (dwExptCode == EXCEPTION_ACCESS_VIOLATION && g_Recompiler != nullptr && Rip >= g_Recompiler->CodeStart() && Rip < g_Recompiler->CodeEnd())
    {
        // RDRAM only faults on writes to pages protected because of recompiled code
        if (MemAddress < g_MMU->RdramSize())
        {
            g_Recompiler->ClearRecompCode_Phys((uint32_t)MemAddress & ~(uint32_t)(HostPageSize - 1), HostPageSize, CRecompiler::Remove_ProtectedMem);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        const uint8_t * SearchEnd = std::min(Rip + CRecompMemory::MaxBlockSize, g_Recompiler->CodeEnd());
        if (FaultRedirect::Redirect((uint64_t &)ProgramCounter, g_Recompiler->CodeStart(), SearchEnd))
        {
            return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
#endif

    bool filtered;
#ifdef _M_ARM64
    filtered = dwExptCode == EXCEPTION_ACCESS_VIOLATION && FilterArm64Exception(MemAddress, lpEP->ContextRecord);
#else
    if (lpEP->ContextRecord->SegCs == 0x23)
    {
        X86_CONTEXT context;
        context.Edi = (uint32_t*)&lpEP->ContextRecord->Rdi;
        context.Esi = (uint32_t*)&lpEP->ContextRecord->Rsi;
        context.Ebx = (uint32_t*)&lpEP->ContextRecord->Rbx;
        context.Edx = (uint32_t*)&lpEP->ContextRecord->Rdx;
        context.Ecx = (uint32_t*)&lpEP->ContextRecord->Rcx;
        context.Eax = (uint32_t*)&lpEP->ContextRecord->Rax;
        context.Eip = (uint32_t*)&lpEP->ContextRecord->Rip;
        context.Esp = (uint32_t*)&lpEP->ContextRecord->Rsp;
        context.Ebp = (uint32_t*)&lpEP->ContextRecord->Rbp;

        filtered = MemAddress <= UINT32_MAX && FilterX86Exception((uint32_t)MemAddress, context);
    }
    else
    {
        LPEXCEPTION_POINTERS lpEP = (LPEXCEPTION_POINTERS)lpExceptionPointer;
        uintptr_t MemAddress = lpEP->ExceptionRecord->ExceptionInformation[1] - (uintptr_t)g_MMU->Rdram();

        AMD64_CONTEXT context;
        context.Rdi = (uint64_t*)&lpEP->ContextRecord->Rdi;
        context.Rsi = (uint64_t*)&lpEP->ContextRecord->Rsi;
        context.Rbx = (uint64_t*)&lpEP->ContextRecord->Rbx;
        context.Rdx = (uint64_t*)&lpEP->ContextRecord->Rdx;
        context.Rcx = (uint64_t*)&lpEP->ContextRecord->Rcx;
        context.Rax = (uint64_t*)&lpEP->ContextRecord->Rax;
        context.Rip = (uint64_t*)&lpEP->ContextRecord->Rip;
        context.Rsp = (uint64_t*)&lpEP->ContextRecord->Rsp;
        context.Rbp = (uint64_t*)&lpEP->ContextRecord->Rbp;

        context.R8 = (uint64_t*)&lpEP->ContextRecord->R8;
        context.R9 = (uint64_t*)&lpEP->ContextRecord->R9;
        context.R10 = (uint64_t*)&lpEP->ContextRecord->R10;
        context.R11 = (uint64_t*)&lpEP->ContextRecord->R11;
        context.R12 = (uint64_t*)&lpEP->ContextRecord->R12;
        context.R13 = (uint64_t*)&lpEP->ContextRecord->R13;
        context.R14 = (uint64_t*)&lpEP->ContextRecord->R14;
        context.R15 = (uint64_t*)&lpEP->ContextRecord->R15;
        FillAMD64VectorContext(context, lpEP->ContextRecord);
        filtered = FilterAMD64Exception(MemAddress, context);
    }
#endif

    if (filtered)
    {
        WriteTrace(TraceExceptionHandler, TraceNotice, "Success!");
        return EXCEPTION_CONTINUE_EXECUTION;
    }

    return EXCEPTION_EXECUTE_HANDLER;
#else
#error unsupported platform
#endif
}
#endif
