#include "stdafx.h"
#include "FaultRedirect.h"
#include "SljitLir.h"

#include <array>
#include <string.h>

#if defined(SLJIT_CONFIG_ARM_64) && SLJIT_CONFIG_ARM_64
#define FAULT_REDIRECT_ARM64
#endif

namespace
{
#ifdef FAULT_REDIRECT_ARM64
    // udf #0x554C, udf #0x414E
    constexpr uint8_t Marker[] = { 0x4C, 0x55, 0x00, 0x00, 0x4E, 0x41, 0x00, 0x00 };

    // The label of an access is after its last instruction, the one that faults
    constexpr ptrdiff_t LabelOffset = 4;
#else
    constexpr uint8_t Marker[] = { 0x0F, 0x0B, 0x4C, 0x55, 0x4E, 0x41, 0x0F, 0x0B };
    constexpr uint8_t ShortJmp = 0xEB;
    constexpr uint8_t NearJmp = 0xE9;
    constexpr uint8_t ShortJe = 0x74;
    constexpr uint8_t NearJe[] = { 0x0F, 0x84 };
    constexpr uint8_t NopNearJmp[] = { 0x90, NearJmp };

    // An access is a single instruction of any length, its label is before it
    constexpr ptrdiff_t LabelOffset = 0;
#endif

    // Enough for the code that EmitAddress() and StoreUnaligned() put between the branch and an access
    constexpr ptrdiff_t MaxBranchDistance = 128;

    /*
     * Indexed by a hash of the address. Accesses that share an entry, or a count
     * left by code that is gone, only lead to a patch after fewer faults.
     */
    std::array<uint8_t, 4096> g_Faults;

    uint8_t & FaultCount(uint64_t Access)
    {
        return g_Faults[(Access * 0x9E3779B97F4A7C15ULL) >> 52];
    }

#ifdef FAULT_REDIRECT_ARM64
    uint32_t ReadInstruction(const uint8_t * Code)
    {
        uint32_t Instruction;
        memcpy(&Instruction, Code, sizeof(Instruction));
        return Instruction;
    }

    // Reads the jump of a marker, returns its end or nullptr
    const uint8_t * ReadJump(const uint8_t * Jump, const uint8_t * CodeEnd, const uint8_t *& Target)
    {
        if (CodeEnd - Jump < 4)
        {
            return nullptr;
        }
        const uint32_t Instruction = ReadInstruction(Jump);
        if ((Instruction & 0xFC000000) != 0x14000000)
        {
            return nullptr;
        }
        Target = Jump + ((int32_t)(Instruction << 6) >> 6) * (ptrdiff_t)4;
        return Jump + 4;
    }
#else
    // Reads the jump of a marker, returns its end or nullptr
    const uint8_t * ReadJump(const uint8_t * Jump, const uint8_t * CodeEnd, const uint8_t *& Target)
    {
        if (CodeEnd - Jump >= 2 && Jump[0] == ShortJmp)
        {
            Target = Jump + 2 + (int8_t)Jump[1];
            return Jump + 2;
        }
        int32_t Offset;
        if (CodeEnd - Jump >= 5 && Jump[0] == NearJmp)
        {
            memcpy(&Offset, Jump + 1, sizeof(Offset));
            Target = Jump + 5 + Offset;
            return Jump + 5;
        }
        return nullptr;
    }
#endif

    bool IsMarker(const uint8_t * Code, const uint8_t * CodeEnd)
    {
        return CodeEnd - Code >= (ptrdiff_t)sizeof(Marker) && memcmp(Code, Marker, sizeof(Marker)) == 0;
    }

    uint8_t * FindColdPath(const uint8_t * Access, const uint8_t * CodeEnd)
    {
        for (const uint8_t * Code = Access; (Code = (const uint8_t *)memchr(Code, Marker[0], CodeEnd - Code)) != nullptr; Code++)
        {
            bool Found = false;
            while (IsMarker(Code, CodeEnd))
            {
                const uint8_t * Target = nullptr;
                const uint8_t * JumpEnd = ReadJump(Code + sizeof(Marker), CodeEnd, Target);
                if (JumpEnd == nullptr)
                {
                    break;
                }
                Found = Found || Target == Access + LabelOffset;
                Code = JumpEnd;
            }
            if (Found)
            {
                return (uint8_t *)Code;
            }
            if (Code >= CodeEnd)
            {
                break;
            }
        }
        return nullptr;
    }

    /*
     * WARNING: this is a hack and not a feature of SLJIT. It overwrites machine
     * code that SLJIT generated, and depends on how SLJIT encodes
     * sljit_emit_cmp(SLJIT_EQUAL) on x86-64: with a JE rel32 or JE rel8, and on
     * ARM64: with a B.EQ. SLJIT can change that in any version.
     *
     * SLJIT can only change the target of a jump (SLJIT_REWRITABLE_JUMP), not its
     * condition, and such a jump would make every memory access slower.
     *
     * When you update SLJIT, change the check for a missing TLB entry in
     * EmitAddress() or add a CPU, run a LUNA_JIT_COMPARE build: SelfTest() stops
     * it if this no longer works. Without the patch games still run correctly,
     * but each poll of a hardware register is a page fault again.
     *
     * Makes the last jump to ColdPath before the access one that is always taken.
     */
    void AlwaysTakeBranch(uint8_t * Access, const uint8_t * ColdPath, const uint8_t * CodeStart)
    {
#ifdef FAULT_REDIRECT_ARM64
        for (uint8_t * Branch = Access - 4; Access - Branch < MaxBranchDistance && Branch >= CodeStart; Branch -= 4)
        {
            const uint32_t Instruction = ReadInstruction(Branch);
            const ptrdiff_t Offset = ((int32_t)(Instruction << 8) >> 13);
            if ((Instruction & 0xFF00001F) == 0x54000000 && Branch + Offset * 4 == ColdPath)
            {
                const uint32_t Always = 0x14000000 | ((uint32_t)Offset & 0x03FFFFFF);
                memcpy(Branch, &Always, sizeof(Always));
                __builtin___clear_cache((char *)Branch, (char *)Branch + sizeof(Always));
                return;
            }
        }
#else
        for (uint8_t * End = Access; Access - End < MaxBranchDistance && End - CodeStart >= 6; End--)
        {
            uint8_t * Near = End - 6;
            int32_t NearOffset;
            memcpy(&NearOffset, Near + sizeof(NearJe), sizeof(NearOffset));
            if (memcmp(Near, NearJe, sizeof(NearJe)) == 0 && End + NearOffset == ColdPath)
            {
                memcpy(Near, NopNearJmp, sizeof(NopNearJmp));
                return;
            }

            uint8_t * Short = End - 2;
            if (Short[0] == ShortJe && End + (int8_t)Short[1] == ColdPath)
            {
                Short[0] = ShortJmp;
                return;
            }
        }
#endif
    }
}

sljit_label * FaultRedirect::EmitAccess(sljit_compiler * Compiler, const std::function<void()> & Emit)
{
    if (LabelOffset != 0)
    {
        Emit();
        return sljit_emit_label(Compiler);
    }
    sljit_label * Label = sljit_emit_label(Compiler);
    Emit();
    return Label;
}

void FaultRedirect::EmitMarker(sljit_compiler * Compiler, sljit_label * Access)
{
#ifdef FAULT_REDIRECT_ARM64
    for (size_t i = 0; i < sizeof(Marker); i += 4)
    {
        uint32_t Instruction = ReadInstruction(Marker + i);
        sljit_emit_op_custom(Compiler, &Instruction, sizeof(Instruction));
    }
#else
    sljit_emit_op_custom(Compiler, (void *)Marker, sizeof(Marker));
#endif
    sljit_set_label(sljit_emit_jump(Compiler, SLJIT_JUMP), Access);
}

bool FaultRedirect::Redirect(uint64_t & Rip, const uint8_t * CodeStart, const uint8_t * CodeEnd)
{
    uint8_t * Access = (uint8_t *)Rip;
    uint8_t * ColdPath = FindColdPath(Access, CodeEnd);
    if (ColdPath == nullptr)
    {
        return false;
    }

    uint8_t & Faults = FaultCount(Rip);
    if (++Faults >= FaultsBeforePatch)
    {
        Faults = 0;
        AlwaysTakeBranch(Access, ColdPath, CodeStart);
    }
    Rip = (uint64_t)ColdPath;
    return true;
}

#ifdef LUNA_JIT_COMPARE

#include <Project64-core/ExceptionHandler.h>
#include <Project64-core/N64System/Mips/MemoryVirtualMem.h>
#include <Project64-core/N64System/SystemGlobals.h>

#include <stdio.h>
#include <unistd.h>

namespace
{
    constexpr size_t CodeBytes = 0x10000;
    constexpr sljit_sw Loaded = 1;
    constexpr sljit_sw Redirected = 2;
    constexpr uint32_t ViCurrentRegister = 0x04400010;

    int g_ColdCalls = 0;

    void SLJIT_FUNC ColdPathCall()
    {
        g_ColdCalls += 1;
    }

    // Returns 1000 * live saved register + where the code ended up
    sljit_sw RunLoad(void * Code, const void * Address)
    {
        volatile sljit_sw Result = 0;
        __except_try()
        {
            Result = ((sljit_sw(SLJIT_FUNC *)(const void *))Code)(Address);
        }
        __except_catch()
        {
            Result = -1;
        }
        __except_endtry()
        return Result;
    }

    sljit_label * EmitTestLoad(sljit_compiler * Compiler)
    {
        return FaultRedirect::EmitAccess(Compiler, [=]()
        {
            sljit_emit_op1(Compiler, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_S0), 0);
        });
    }

    // Stack accesses have the offset in the access, SLJIT splits large ones on ARM64
    bool OffsetTest(void * Code, bool Store, bool Float, sljit_sw Offset)
    {
        sljit_compiler * Compiler = sljit_create_compiler(nullptr);
        sljit_emit_enter(Compiler, 0, SLJIT_ARGS1(W, P), 2 | SLJIT_ENTER_FLOAT(1), 1, 0);
        sljit_emit_op1(Compiler, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 0);
        sljit_emit_fset32(Compiler, SLJIT_FR0, 0.0f);
        sljit_label * Access = FaultRedirect::EmitAccess(Compiler, [=]()
        {
            const sljit_s32 Reg = Float ? SLJIT_FR0 : SLJIT_R0;
            const sljit_s32 Dst = Store ? SLJIT_MEM1(SLJIT_S0) : Reg;
            const sljit_s32 Src = Store ? Reg : SLJIT_MEM1(SLJIT_S0);
            if (Float)
            {
                sljit_emit_fop1(Compiler, SLJIT_MOV_F32, Dst, Store ? Offset : 0, Src, Store ? 0 : Offset);
            }
            else
            {
                sljit_emit_op1(Compiler, SLJIT_MOV32, Dst, Store ? Offset : 0, Src, Store ? 0 : Offset);
            }
        });
        sljit_emit_return(Compiler, SLJIT_MOV, SLJIT_IMM, Loaded);
        FaultRedirect::EmitMarker(Compiler, Access);
        sljit_emit_return(Compiler, SLJIT_MOV, SLJIT_IMM, Redirected);

        sljit_generate_code_buffer Buffer = { Code, CodeBytes, 0 };
        void * Entry = sljit_generate_code(Compiler, SLJIT_GENERATE_CODE_BUFFER, &Buffer);
        sljit_free_compiler(Compiler);
        if (Entry == nullptr)
        {
            return false;
        }

        uint8_t * Rdram = g_MMU->Rdram();
        uint32_t Saved;
        memcpy(&Saved, Rdram, sizeof(Saved));
        const bool Passed = RunLoad(Entry, Rdram - Offset) == Loaded && RunLoad(Entry, Rdram + ViCurrentRegister - Offset) == Redirected;
        memcpy(Rdram, &Saved, sizeof(Saved));
        return Passed;
    }

    bool OffsetTests(void * Code)
    {
        bool Passed = true;
        for (sljit_sw Offset : { 0, 0xFC, 0x100, 0x3FFC, 0x7008, -0x100, -0x104, -0x7008 })
        {
            for (int Kind = 0; Kind < 4; Kind++)
            {
                const bool Store = (Kind & 1) != 0, Float = (Kind & 2) != 0;
                if (!OffsetTest(Code, Store, Float, Offset))
                {
                    fprintf(stderr, "sljit fault offset test: %s %s with offset %ld failed\n", Float ? "float" : "integer", Store ? "store" : "load", (long)Offset);
                    Passed = false;
                }
            }
        }
        return Passed;
    }

    // Padding moves the cold path away, SLJIT uses a longer jump to reach it
    bool PatchTest(void * Code, int Padding)
    {
        sljit_compiler * Compiler = sljit_create_compiler(nullptr);
        sljit_emit_enter(Compiler, 0, SLJIT_ARGS1(W, P), 2, 1, 0);
        sljit_emit_op1(Compiler, SLJIT_MOV, SLJIT_R1, 0, SLJIT_IMM, 0);
        sljit_jump * Branch = sljit_emit_cmp(Compiler, SLJIT_EQUAL, SLJIT_R1, 0, SLJIT_IMM, -1);
        sljit_label * Access = EmitTestLoad(Compiler);
        sljit_emit_return(Compiler, SLJIT_MOV, SLJIT_IMM, Loaded);
        for (int i = 0; i < Padding; i++)
        {
            sljit_emit_op0(Compiler, SLJIT_NOP);
        }
        FaultRedirect::EmitMarker(Compiler, Access);
        sljit_set_label(Branch, sljit_emit_label(Compiler));
        sljit_emit_return(Compiler, SLJIT_MOV, SLJIT_IMM, Redirected);

        sljit_generate_code_buffer Buffer = { Code, CodeBytes, 0 };
        void * Entry = sljit_generate_code(Compiler, SLJIT_GENERATE_CODE_BUFFER, &Buffer);
        if (Entry == nullptr)
        {
            sljit_free_compiler(Compiler);
            return false;
        }
        FaultCount(sljit_get_label_addr(Access) - LabelOffset) = 0;
        sljit_free_compiler(Compiler);

        const uint8_t * Rdram = g_MMU->Rdram();
        bool Passed = true;
        for (uint32_t i = 0; i < FaultRedirect::FaultsBeforePatch; i++)
        {
            Passed = Passed && RunLoad(Entry, Rdram) == Loaded;
            Passed = Passed && RunLoad(Entry, Rdram + ViCurrentRegister) == Redirected;
        }
        // RDRAM does not fault, only the patched jump leads to the cold path
        Passed = Passed && RunLoad(Entry, Rdram) == Redirected;
        return Passed;
    }
}

void FaultRedirect::SelfTest()
{
    void * Code = *g_RecompPos;
    sljit_compiler * Compiler = sljit_create_compiler(nullptr);
    sljit_emit_enter(Compiler, 0, SLJIT_ARGS1(W, P), 2, 2, 0);
    sljit_emit_op1(Compiler, SLJIT_MOV, SLJIT_S1, 0, SLJIT_IMM, 7000);
    sljit_label * Access = EmitTestLoad(Compiler);
    sljit_emit_op2(Compiler, SLJIT_ADD, SLJIT_R0, 0, SLJIT_S1, 0, SLJIT_IMM, Loaded);
    sljit_emit_return(Compiler, SLJIT_MOV, SLJIT_R0, 0);
    EmitMarker(Compiler, Access);
    sljit_emit_icall(Compiler, SLJIT_CALL, SLJIT_ARGS0V(), SLJIT_IMM, SLJIT_FUNC_ADDR(ColdPathCall));
    sljit_emit_op2(Compiler, SLJIT_ADD, SLJIT_R0, 0, SLJIT_S1, 0, SLJIT_IMM, Redirected);
    sljit_emit_return(Compiler, SLJIT_MOV, SLJIT_R0, 0);

    sljit_generate_code_buffer Buffer = { Code, CodeBytes, 0 };
    void * Entry = sljit_generate_code(Compiler, SLJIT_GENERATE_CODE_BUFFER, &Buffer);
    sljit_free_compiler(Compiler);

    const uint8_t * Rdram = g_MMU->Rdram();
    sljit_sw Memory = Entry != nullptr ? RunLoad(Entry, Rdram) : 0;
    int CallsAfterMemory = g_ColdCalls;
    sljit_sw Hardware = Entry != nullptr ? RunLoad(Entry, Rdram + ViCurrentRegister) : 0;
    bool Passed = Memory == 7000 + Loaded && CallsAfterMemory == 0 && Hardware == 7000 + Redirected && g_ColdCalls == 1;
    fprintf(stderr, "sljit fault test: %s (memory %ld, hardware %ld, cold path calls %d)\n",
        Passed ? "PASS" : "FAIL", (long)Memory, (long)Hardware, g_ColdCalls);

    bool ShortPatched = PatchTest(Code, 0);
    bool NearPatched = PatchTest(Code, 256);
    fprintf(stderr, "sljit fault patch test: %s (short jump %s, near jump %s)\n", ShortPatched && NearPatched ? "PASS" : "FAIL",
        ShortPatched ? "ok" : "not patched", NearPatched ? "ok" : "not patched");
    bool OffsetsPassed = OffsetTests(Code);
    fprintf(stderr, "sljit fault offset test: %s\n", OffsetsPassed ? "PASS" : "FAIL");
    if (!Passed || !ShortPatched || !NearPatched || !OffsetsPassed)
    {
        _exit(3);
    }
}

#endif
