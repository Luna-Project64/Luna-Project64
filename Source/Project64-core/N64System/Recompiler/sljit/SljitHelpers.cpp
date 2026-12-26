#include "stdafx.h"
#include "SljitHelpers.h"
#include <Project64-core/Debugger.h>
#include <Project64-core/N64System/Interpreter/InterpreterCPU.h>
#include <Project64-core/N64System/Interpreter/InterpreterOps.h>
#include <Project64-core/N64System/Mips/MemoryVirtualMem.h>
#include <Project64-core/N64System/Mips/SystemTiming.h>
#include <Project64-core/N64System/N64System.h>
#include <Project64-core/N64System/Recompiler/Recompiler.h>
#include <Project64-core/N64System/SystemGlobals.h>
#include <Common/Platform.h>

namespace
{
    class CInterpreterTable :
        public R4300iOp
    {
    public:
        static void Run(uint32_t Opcode)
        {
            m_Opcode.Hex = Opcode;
            Jump_Opcode[m_Opcode.op]();
        }
    };

    constexpr int UnknownRounding = -1;
    int g_HostRounding = UnknownRounding;

    /*
     * Recompiled code relies on the host using the rounding mode of the N64.
     * Reading the mode of the host for each block is slow, so it is tracked.
     */
    void SyncRounding()
    {
        if (g_HostRounding != g_Reg->m_RoundingModel)
        {
            fesetround(g_Reg->m_RoundingModel);
            g_HostRounding = g_Reg->m_RoundingModel;
        }
    }

    // The interpreter sets the mode of the host by itself when it runs several opcodes
    void InterpretOps(int32_t Cycles)
    {
        CInterpreterCPU::ExecuteOps(Cycles);
        g_HostRounding = UnknownRounding;
    }

    void RunTimers()
    {
        if (*g_NextTimer < 0)
        {
            g_SystemTimer->TimerDone();
        }
    }

    bool RunEvents()
    {
        if (g_SystemEvents->DoSomething() == 0)
        {
            return false;
        }
        g_SystemEvents->ExecuteEvents();
        return true;
    }
}

intptr_t SljitHelpers::InterpretOpcode(uint32_t Opcode, uint32_t PC, uint32_t PendingCycles, uint32_t Flags)
{
    // No opcode can jump here, so it shows whether the opcode wrote a target
    constexpr uint32_t NoTarget = 1;

    const bool DelaySlot = (Flags & InDelaySlot) != 0;
    const bool Exact = (Flags & ExactTimer) != 0;
    uint32_t & ProgramCounter = g_Reg->m_PROGRAM_COUNTER;

    if (Exact)
    {
        *g_NextTimer -= PendingCycles;
    }
    ProgramCounter = PC;
    R4300iOp::m_NextInstruction = DelaySlot ? JUMP : NORMAL;
    R4300iOp::m_JumpToLocation = NoTarget;
    R4300iOp::m_TestTimer = (Flags & TestTimer) != 0;

    CInterpreterTable::Run(Opcode);
    g_Reg->m_GPR[0].DW = 0;

    const bool Jumped = R4300iOp::m_NextInstruction == JUMP && R4300iOp::m_JumpToLocation != NoTarget;
    const bool Trapped = !DelaySlot && ProgramCounter != PC;
    R4300iOp::m_NextInstruction = NORMAL;

    if (Jumped || Trapped)
    {
        *g_NextTimer -= (Exact ? 0 : PendingCycles) + g_System->CountPerOp();
        if (Jumped)
        {
            const bool Check = R4300iOp::m_JumpToLocation < ProgramCounter || R4300iOp::m_TestTimer;
            ProgramCounter = R4300iOp::m_JumpToLocation;
            if (Check)
            {
                R4300iOp::m_TestTimer = false;
                RunTimers();
                RunEvents();
            }
        }
        else
        {
            // The interpreter steps over the first opcode of the trap handler
            ProgramCounter += 4;
        }
        return 1;
    }

    R4300iOp::m_TestTimer = false;
    if (Exact)
    {
        *g_NextTimer += PendingCycles;
    }
    SyncRounding();
    return g_System->m_EndEmulation ? 1 : 0;
}

intptr_t SljitHelpers::CheckTimers()
{
    RunTimers();
    if (RunEvents() || g_System->m_EndEmulation)
    {
        return 1;
    }
    SyncRounding();
    return 0;
}

void SljitHelpers::PermLoop()
{
    CInterpreterCPU::InPermLoop();
    g_SystemTimer->TimerDone();
    RunEvents();
}

void SljitHelpers::PermLoopAtBranch(int32_t PendingCycles)
{
    *g_NextTimer -= PendingCycles;
    CInterpreterCPU::InPermLoop();
    *g_NextTimer += PendingCycles;
    SyncRounding();
}

void SljitHelpers::OverflowDelaySlot(uint32_t PC, uint32_t PendingCycles, uint32_t TargetPC, uint32_t Flags)
{
    const uint32_t CountPerOp = g_System->CountPerOp();
    const bool SelfJump = TargetPC == PC;

    *g_NextTimer -= PendingCycles - CountPerOp;
    g_Reg->m_PROGRAM_COUNTER = PC;
    if (SelfJump && (Flags & OverflowPermLoopAtBranch) != 0)
    {
        CInterpreterCPU::InPermLoop();
    }
    *g_NextTimer -= CountPerOp;

    g_Reg->m_PROGRAM_COUNTER = PC + 4;
    R4300iOp::m_JumpToLocation = TargetPC;
    R4300iOp::m_NextInstruction = SelfJump && (Flags & OverflowPermLoop) != 0 ? PERMLOOP_DELAY_DONE : JUMP;
    R4300iOp::m_TestTimer = (Flags & OverflowTestTimer) != 0;
    InterpretOps(CountPerOp);
}

void SljitHelpers::ClearCache(uint32_t Address)
{
    g_Recompiler->ClearRecompCode_Virt(Address, 0x20, CRecompiler::Remove_Cache);
    SyncRounding();
}

void SljitHelpers::BreakPoint()
{
    g_Settings->SaveBool(Debugger_SteppingOps, true);
    do
    {
        g_Debugger->WaitForStep();
        if (CDebugSettings::SkipOp())
        {
            // Skip command if instructed by the debugger
            g_Settings->SaveBool(Debugger_SkipOp, false);
            g_Reg->m_PROGRAM_COUNTER += 4;
            continue;
        }
        InterpretOps(g_System->CountPerOp());
    } while (CDebugSettings::isStepping());

    if (R4300iOp::m_NextInstruction != NORMAL)
    {
        InterpretOps(g_System->CountPerOp());
    }
}

void SljitHelpers::BreakPointDelaySlot()
{
    InterpretOps(g_System->CountPerOp());
    if (g_Debugger->ExecutionBP(g_Reg->m_PROGRAM_COUNTER))
    {
        BreakPoint();
    }
    if (R4300iOp::m_NextInstruction != NORMAL)
    {
        InterpretOps(g_System->CountPerOp());
    }
}

void SljitHelpers::ForgetRounding()
{
    g_HostRounding = UnknownRounding;
}

void SljitHelpers::Execute(void(*Block)())
{
    SyncRounding();
    ((void(*)(void *))Block)(g_System->StateBase());
}
