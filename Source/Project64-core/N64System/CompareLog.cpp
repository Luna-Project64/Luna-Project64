#include "stdafx.h"
#include "CompareLog.h"

#ifdef LUNA_JIT_COMPARE

#include <Project64-core/N64System/Mips/MemoryVirtualMem.h>
#include <Project64-core/N64System/Mips/Register.h>
#include <Project64-core/N64System/SystemGlobals.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace
{
    constexpr uint64_t RdramInterval = 64;

    FILE * g_File = nullptr;
    uint64_t g_Event = 0;
    uint64_t g_LastEvent = 0;
    uint64_t g_BreakEvent = 0;

    uint64_t EnvNumber(const char * Name)
    {
        const char * Value = getenv(Name);
        return Value != nullptr ? strtoull(Value, nullptr, 0) : 0;
    }

    uint64_t Hash(const void * Data, size_t Size)
    {
        const uint8_t * Bytes = (const uint8_t *)Data;
        uint64_t Result = 0xCBF29CE484222325ULL ^ Size;
        for (size_t i = 0; i < Size; i += sizeof(uint64_t))
        {
            uint64_t Word = 0;
            memcpy(&Word, Bytes + i, Size - i < sizeof(Word) ? Size - i : sizeof(Word));
            Result = (Result ^ Word) * 0x9E3779B97F4A7C15ULL;
            Result ^= Result >> 32;
        }
        return Result;
    }
}

CompareLog::Cpu CompareLog::ForcedCpu()
{
    const char * Value = getenv("LUNA_COMPARE_CPU");
    if (Value == nullptr)
    {
        return Cpu::FromSettings;
    }
    if (strcmp(Value, "interpreter") == 0)
    {
        return Cpu::Interpreter;
    }
    if (strcmp(Value, "recompiler") == 0)
    {
        return Cpu::Recompiler;
    }
    fprintf(stderr, "LUNA_COMPARE_CPU: unknown value \"%s\"\n", Value);
    _exit(2);
}

void CompareLog::Start()
{
    const char * Path = getenv("LUNA_COMPARE_LOG");
    if (Path == nullptr || g_File != nullptr)
    {
        return;
    }
    g_File = fopen(Path, "w");
    if (g_File == nullptr)
    {
        perror(Path);
        _exit(2);
    }
    g_LastEvent = EnvNumber("LUNA_COMPARE_EVENTS");
    g_BreakEvent = EnvNumber("LUNA_COMPARE_BREAK");
    g_Settings->SaveBool(GameRunning_LimitFPS, false);
}

void CompareLog::TimerEvent(CRegisters & Reg, int32_t NextTimer, int32_t Timer)
{
    if (g_File == nullptr)
    {
        return;
    }

    g_Event += 1;
    if (g_Event == g_BreakEvent)
    {
        Reg.m_GPR[8].UW[0] ^= 1;
    }

    fprintf(g_File, "%llu pc=%08X timer=%d next=%d gpr=%016llX hilo=%016llX cp0=%016llX fpr=%016llX fcr=%08X",
        (unsigned long long)g_Event, Reg.m_PROGRAM_COUNTER, Timer, NextTimer,
        (unsigned long long)Hash(Reg.m_GPR, sizeof(Reg.m_GPR)),
        (unsigned long long)(Hash(&Reg.m_HI, sizeof(Reg.m_HI)) ^ (Hash(&Reg.m_LO, sizeof(Reg.m_LO)) << 1)),
        (unsigned long long)Hash(Reg.m_CP0, sizeof(Reg.m_CP0)),
        (unsigned long long)Hash(Reg.m_FPR, sizeof(Reg.m_FPR)),
        Reg.m_FPCR[31]);
    if (g_Event % RdramInterval == 0)
    {
        fprintf(g_File, " rdram=%016llX", (unsigned long long)Hash(g_MMU->Rdram(), g_MMU->RdramSize()));
    }
    fputc('\n', g_File);
    if (g_Event % RdramInterval == 0)
    {
        fflush(g_File);
    }

    if (g_Event == g_LastEvent)
    {
        fclose(g_File);
        _exit(0);
    }
}

#endif
