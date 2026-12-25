#include "stdafx.h"
#include "FaultTable.h"

CFaultTable g_FaultTable;

#ifdef LUNA_JIT_COMPARE

#include <Project64-core/ExceptionHandler.h>
#include <Project64-core/N64System/LowMemory.h>
#include <Project64-core/N64System/Mips/MemoryVirtualMem.h>
#include <Project64-core/N64System/SystemGlobals.h>
#include <sljit/sljit_src/sljitLir.h>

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
}

void SljitFaultSelfTest()
{
    void * Code = AllocateLowPages(CodeBytes, true);
    sljit_compiler * Compiler = sljit_create_compiler(nullptr);
    sljit_emit_enter(Compiler, 0, SLJIT_ARGS1(W, P), 2, 2, 0);
    sljit_emit_op1(Compiler, SLJIT_MOV, SLJIT_S1, 0, SLJIT_IMM, 7000);
    sljit_label * Access = sljit_emit_label(Compiler);
    sljit_emit_op1(Compiler, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_S0), 0);
    sljit_emit_op2(Compiler, SLJIT_ADD, SLJIT_R0, 0, SLJIT_S1, 0, SLJIT_IMM, Loaded);
    sljit_emit_return(Compiler, SLJIT_MOV, SLJIT_R0, 0);
    sljit_label * ColdPath = sljit_emit_label(Compiler);
    sljit_emit_icall(Compiler, SLJIT_CALL, SLJIT_ARGS0V(), SLJIT_IMM, SLJIT_FUNC_ADDR(ColdPathCall));
    sljit_emit_op2(Compiler, SLJIT_ADD, SLJIT_R0, 0, SLJIT_S1, 0, SLJIT_IMM, Redirected);
    sljit_emit_return(Compiler, SLJIT_MOV, SLJIT_R0, 0);

    sljit_generate_code_buffer Buffer = { Code, CodeBytes, 0 };
    void * Entry = sljit_generate_code(Compiler, SLJIT_GENERATE_CODE_BUFFER, &Buffer);
    uintptr_t AccessAddress = sljit_get_label_addr(Access);
    g_FaultTable.Add(AccessAddress, sljit_get_label_addr(ColdPath));
    sljit_free_compiler(Compiler);

    const uint8_t * Rdram = g_MMU->Rdram();
    sljit_sw Memory = Entry != nullptr ? RunLoad(Entry, Rdram) : 0;
    int CallsAfterMemory = g_ColdCalls;
    sljit_sw Hardware = Entry != nullptr ? RunLoad(Entry, Rdram + ViCurrentRegister) : 0;
    bool Passed = Memory == 7000 + Loaded && CallsAfterMemory == 0 && Hardware == 7000 + Redirected && g_ColdCalls == 1;
    fprintf(stderr, "sljit fault test: %s (memory %ld, hardware %ld, cold path calls %d)\n",
        Passed ? "PASS" : "FAIL", (long)Memory, (long)Hardware, g_ColdCalls);

    g_FaultTable.RemoveRange(AccessAddress, AccessAddress + 1);
    FreeLowPages(Code, CodeBytes);
    if (!Passed)
    {
        _exit(3);
    }
}

#endif
