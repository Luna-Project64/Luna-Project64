#include "stdafx.h"
#include "SljitSelfTest.h"

#ifdef LUNA_JIT_COMPARE

#include "FaultRedirect.h"
#include "SljitHelpers.h"
#include <Project64-core/N64System/Interpreter/InterpreterCPU.h>
#include <Project64-core/N64System/Interpreter/InterpreterOps.h>
#include <Project64-core/N64System/Mips/MemoryVirtualMem.h>
#include <Project64-core/N64System/Mips/OpcodeName.h>
#include <Project64-core/N64System/Mips/SystemTiming.h>
#include <Project64-core/N64System/N64System.h>
#include <Project64-core/N64System/Recompiler/CodeBlock.h>
#include <Project64-core/N64System/SystemGlobals.h>

#include <chrono>
#include <fenv.h>
#include <map>
#include <random>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <string.h>
#include <unistd.h>
#include <vector>

namespace
{
    constexpr uint32_t CodeStart = 0x80300000;
    constexpr uint32_t CodeEnd = 0x80310000;
    constexpr uint32_t DataStart = 0x80200000;
    constexpr uint32_t DataBytes = 0x1000;
    constexpr int32_t TimerStart = 0x10000000;
    constexpr int MaxSteps = 20000;

    // Registers that random code does not write
    constexpr uint32_t LoopCounter = 27;
    constexpr uint32_t DataPointer = 28;
    constexpr uint32_t UncachedPointer = 29;
    constexpr uint32_t HardwarePointer = 30;

    struct CpuState
    {
        MIPS_DWORD Gpr[32], Hi, Lo, Fpr[32];
        uint32_t Fpcr[32], Cp0[33];
        int32_t RoundingModel;
        uint32_t LLBit;
    };

    void Save(CpuState & State)
    {
        memcpy(State.Gpr, g_Reg->m_GPR, sizeof(State.Gpr));
        memcpy(State.Fpr, g_Reg->m_FPR, sizeof(State.Fpr));
        memcpy(State.Fpcr, g_Reg->m_FPCR, sizeof(State.Fpcr));
        memcpy(State.Cp0, g_Reg->m_CP0, sizeof(State.Cp0));
        State.Hi = g_Reg->m_HI;
        State.Lo = g_Reg->m_LO;
        State.RoundingModel = g_Reg->m_RoundingModel;
        State.LLBit = g_Reg->m_LLBit;
    }

    void Restore(const CpuState & State)
    {
        memcpy(g_Reg->m_GPR, State.Gpr, sizeof(State.Gpr));
        memcpy(g_Reg->m_FPR, State.Fpr, sizeof(State.Fpr));
        memcpy(g_Reg->m_FPCR, State.Fpcr, sizeof(State.Fpcr));
        memcpy(g_Reg->m_CP0, State.Cp0, sizeof(State.Cp0));
        g_Reg->m_HI = State.Hi;
        g_Reg->m_LO = State.Lo;
        g_Reg->m_RoundingModel = State.RoundingModel;
        g_Reg->m_LLBit = State.LLBit;
        g_Reg->FixFpuLocations();
    }

    struct Result
    {
        CpuState State;
        std::vector<uint8_t> Data;
        int32_t Cycles;
        bool Finished;
    };

    class CTester
    {
    public:
        explicit CTester(uint64_t Seed) : m_Random(Seed) {}

        // Returns the number of failures
        int Run(double Seconds)
        {
            const size_t OpCount = Definitions().size();
            Save(m_Before);
            const int32_t Timer = *g_NextTimer;
            const uint32_t PC = g_Reg->m_PROGRAM_COUNTER;
            uint8_t * Rdram = g_MMU->Rdram();
            std::vector<uint8_t> SavedCode(Rdram + (CodeStart & 0x1FFFFFFF), Rdram + (CodeStart & 0x1FFFFFFF) + 0x2000);
            std::vector<uint8_t> SavedData(Rdram + (DataStart & 0x1FFFFFFF), Rdram + (DataStart & 0x1FFFFFFF) + DataBytes);

            auto Start = std::chrono::steady_clock::now();
            auto Elapsed = [&]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - Start).count(); };
            uint64_t Tests = 0;
            CheckPatchedAccesses();
            CheckStrictAlignment();
            while (Elapsed() < Seconds / 2)
            {
                for (size_t Op = 0; Op < OpCount; Op++)
                {
                    std::vector<uint32_t> Code = { RandomOp(Op) };
                    const std::string Name = R4300iOpcodeName(Code[0], CodeStart);
                    Check(Code, Name.substr(0, Name.find_first_of(" \t")));
                    Tests++;
                }
            }
            while (Elapsed() < Seconds && m_Failures.size() < 60)
            {
                Check(RandomProgram(), "program");
                Tests++;
            }

            memcpy(Rdram + (CodeStart & 0x1FFFFFFF), SavedCode.data(), SavedCode.size());
            memcpy(Rdram + (DataStart & 0x1FFFFFFF), SavedData.data(), SavedData.size());
            *g_NextTimer = Timer;
            g_SystemTimer->UpdateTimers();
            Restore(m_Before);
            g_Reg->m_PROGRAM_COUNTER = PC;

            for (const auto & Failure : m_Failures)
            {
                fprintf(stderr, "sljit test: %s failed %d times\n", Failure.first.c_str(), Failure.second);
            }
            fprintf(stderr, "sljit test: %s, %llu tests of %d opcodes\n", m_Failures.empty() ? "PASS" : "FAIL", (unsigned long long)Tests, (int)OpCount);
            return (int)m_Failures.size();
        }

    private:
        uint32_t Rand(uint32_t Limit) { return (uint32_t)(m_Random() % Limit); }

        uint32_t Source() { return Rand(8) == 0 ? 0 : Rand(LoopCounter); }
        uint32_t FloatRegister() { return Rand(32) & (Rand(4) == 0 ? ~0u : ~1u); }
        uint32_t Target() { return Rand(12) == 0 ? 0 : Rand(LoopCounter); }

        uint64_t RandomInteger()
        {
            static const uint64_t Edges[] =
            {
                0, 1, 2, 31, 32, 63, 64, 0x7FFF, 0x8000, 0xFFFF, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x100000000ULL,
                0x7FFFFFFFFFFFFFFFULL, 0x8000000000000000ULL, 0xFFFFFFFF80000000ULL, 0xFFFFFFFF7FFFFFFFULL, ~0ULL, ~1ULL,
            };
            switch (Rand(4))
            {
            case 0: return Edges[Rand(sizeof(Edges) / sizeof(Edges[0]))];
            case 1: return (int64_t)(int32_t)m_Random();
            case 2: return (int64_t)(int32_t)(Rand(200) - 100);
            }
            return m_Random();
        }

        uint32_t RandomFloat()
        {
            static const float Edges[] = { 0.0f, 0.5f, 1.0f, 1.5f, 2.5f, 3.5f, 0.49999997f, 8388607.5f, 2147483520.0f, 2147483648.0f, 1e10f, 1e30f, 1e-30f, 1e-40f, 3.4e38f };
            static const uint32_t Special[] = { 0x7F800000, 0x7FC00000, 0x7FBFFFFF, 0x7F800001, 1 };
            uint32_t Bits;
            float Value;
            switch (Rand(4))
            {
            case 0: Value = Edges[Rand(sizeof(Edges) / sizeof(Edges[0]))]; memcpy(&Bits, &Value, 4); break;
            case 1: Value = (float)(int32_t)m_Random() / (float)(1 << Rand(31)); memcpy(&Bits, &Value, 4); break;
            case 2: Bits = Rand(4) == 0 ? Special[Rand(5)] : (uint32_t)m_Random(); break;
            default: Value = (float)(int32_t)(Rand(2000) - 1000) / 4.0f; memcpy(&Bits, &Value, 4); break;
            }
            return Bits ^ (Rand(2) << 31);
        }

        uint64_t RandomDouble()
        {
            uint32_t Single = RandomFloat();
            float Value;
            memcpy(&Value, &Single, 4);
            double Double = Value;
            uint64_t Bits;
            if (Rand(4) == 0)
            {
                Double = (double)(int64_t)m_Random() / (double)(1ULL << Rand(63));
            }
            memcpy(&Bits, &Double, 8);
            return Rand(8) == 0 ? m_Random() : Bits;
        }

        static uint32_t R(uint32_t Funct, uint32_t Rs, uint32_t Rt, uint32_t Rd, uint32_t Sa) { return Rs << 21 | Rt << 16 | Rd << 11 | Sa << 6 | Funct; }
        static uint32_t I(uint32_t Op, uint32_t Rs, uint32_t Rt, uint32_t Value) { return Op << 26 | Rs << 21 | Rt << 16 | (Value & 0xFFFF); }

        enum KIND { Shift, Three, HiLoFrom, HiLoTo, Two, Immediate, Memory, Memory1, Float, FloatMove, FloatControl, Cp0From, Cp0To, Hardware, StackAdd, StackSet };

        struct Definition
        {
            KIND Kind;
            uint32_t Code;
            uint32_t Detail;
        };

        static const std::vector<Definition> & Definitions()
        {
            static const std::vector<Definition> List = []()
            {
                std::vector<Definition> Ops;
                for (uint32_t Funct : { 0, 2, 3, 56, 58, 59, 60, 62, 63 }) { Ops.push_back({ Shift, Funct, 0 }); }
                for (uint32_t Funct : { 4, 6, 7, 20, 22, 23, 32, 33, 34, 35, 36, 37, 38, 39, 42, 43, 44, 45, 46, 47 }) { Ops.push_back({ Three, Funct, 0 }); }
                for (uint32_t Funct : { 16, 18 }) { Ops.push_back({ HiLoFrom, Funct, 0 }); }
                for (uint32_t Funct : { 17, 19 }) { Ops.push_back({ HiLoTo, Funct, 0 }); }
                for (uint32_t Funct : { 24, 25, 26, 27, 28, 29, 30, 31 }) { Ops.push_back({ Two, Funct, 0 }); }
                for (uint32_t Op : { 8, 9, 10, 11, 12, 13, 14, 15, 25 }) { Ops.push_back({ Immediate, Op, 0 }); }
                const uint32_t Accesses[][2] =
                {
                    { 26, 1 }, { 27, 1 }, { 32, 1 }, { 33, 2 }, { 34, 1 }, { 35, 4 }, { 36, 1 }, { 37, 2 }, { 38, 1 }, { 39, 4 }, { 40, 1 }, { 41, 2 },
                    { 42, 1 }, { 43, 4 }, { 44, 1 }, { 45, 1 }, { 46, 1 }, { 48, 4 }, { 55, 8 }, { 56, 4 }, { 63, 8 },
                };
                for (const auto & Access : Accesses) { Ops.push_back({ Memory, Access[0], Access[1] }); }
                for (const auto & Access : { std::pair<uint32_t, uint32_t>{ 49, 4 }, { 53, 8 }, { 57, 4 }, { 61, 8 } }) { Ops.push_back({ Memory1, Access.first, Access.second }); }
                for (uint32_t Format : { 16, 17 })
                {
                    for (uint32_t Funct = 0; Funct < 16; Funct++) { Ops.push_back({ Float, Funct, Format }); }
                    for (uint32_t Funct = 48; Funct < 64; Funct++) { Ops.push_back({ Float, Funct, Format }); }
                    Ops.push_back({ Float, Format == 16 ? 33u : 32u, Format });
                    Ops.push_back({ Float, 36, Format });
                    Ops.push_back({ Float, 37, Format });
                }
                for (uint32_t Format : { 20, 21 })
                {
                    Ops.push_back({ Float, 32, Format });
                    Ops.push_back({ Float, 33, Format });
                }
                for (uint32_t Format : { 0, 1, 4, 5 }) { Ops.push_back({ FloatMove, Format, 0 }); }
                for (uint32_t Format : { 2, 6 }) { Ops.push_back({ FloatControl, Format, 0 }); }
                Ops.push_back({ Cp0From, 0, 0 });
                Ops.push_back({ Cp0To, 0, 0 });
                Ops.push_back({ Hardware, 35, 0 });
                Ops.push_back({ StackAdd, 9, 0 });
                Ops.push_back({ StackSet, 37, 0 });
                return Ops;
            }();
            return List;
        }

        uint32_t RandomOp(size_t Index)
        {
            const Definition & Op = Definitions()[Index];
            static const uint32_t PlainCp0[] = { 0, 2, 3, 5, 10, 14, 16, 18, 19, 28, 29, 30 };
            switch (Op.Kind)
            {
            case Shift: return R(Op.Code, 0, Source(), Target(), Rand(32));
            case Three: return R(Op.Code, Source(), Source(), Target(), 0);
            case HiLoFrom: return R(Op.Code, 0, 0, Target(), 0);
            case HiLoTo: return R(Op.Code, Source(), 0, 0, 0);
            case Two: return R(Op.Code, Source(), Source(), 0, 0);
            case Immediate: return I(Op.Code, Op.Code == 15 ? 0 : Source(), Target(), (uint32_t)RandomInteger());
            case Memory:
            case Memory1:
                return I(Op.Code, Rand(2) ? DataPointer : UncachedPointer, Op.Kind == Memory ? Target() : FloatRegister(), (Rand(0x200) - 0x100) & ~(Rand(4) == 0 ? 0 : Op.Detail - 1));
            case Float:
                return 17u << 26 | Op.Detail << 21 | FloatRegister() << 16 | FloatRegister() << 11 | (Op.Code >= 48 ? 0 : FloatRegister() << 6) | Op.Code;
            case FloatMove: return 17u << 26 | Op.Code << 21 | (Op.Code < 4 ? Target() : Source()) << 16 | FloatRegister() << 11;
            case FloatControl: return 17u << 26 | Op.Code << 21 | (Op.Code < 4 ? Target() : Source()) << 16 | (Op.Code == 2 && Rand(4) == 0 ? 0u : 31u) << 11;
            case Cp0From: return 16u << 26 | Target() << 16 | PlainCp0[Rand(12)] << 11;
            case Cp0To: return 16u << 26 | 4 << 21 | Source() << 16 | PlainCp0[Rand(12)] << 11;
            case StackAdd: return I(Op.Code, 29, 29, (Rand(7) - 3) * 8);
            case StackSet: return R(Op.Code, Rand(4) == 0 ? 29u : 28u, 0, 29, 0);
            case Hardware:
                {
                    static const uint32_t Offsets[] = { 0x00, 0x04, 0x08, 0x14, 0x18, 0x24 };
                    return I(Op.Code, HardwarePointer, Target(), Offsets[Rand(6)]);
                }
            }
            return 0;
        }

        uint32_t RandomAny() { return RandomOp(Rand((uint32_t)Definitions().size())); }

        // Straight code, forward branches of all kinds and counted loops
        std::vector<uint32_t> RandomProgram()
        {
            std::vector<uint32_t> Code;
            const uint32_t Parts = 1 + Rand(5);
            // Some programs cross a page
            m_Offset = Rand(3) == 0 ? 0x1000 - 4 * (1 + Rand(30)) : 0;
            for (uint32_t Part = 0; Part < Parts; Part++)
            {
                AddStraight(Code, Rand(12));
                switch (Rand(4))
                {
                case 0:
                    {
                        const uint32_t Skipped = 1 + Rand(4);
                        Code.push_back(RandomBranch(Skipped + 1));
                        Code.push_back(RandomAny());
                        AddStraight(Code, Skipped);
                    }
                    break;
                case 1:
                    {
                        const uint32_t Body = 1 + Rand(8);
                        Code.push_back(I(9, 0, LoopCounter, 1 + Rand(4)));
                        AddStraight(Code, Body);
                        const bool Inner = Rand(2) == 0;
                        if (Inner)
                        {
                            Code.push_back(RandomBranch(3));
                            Code.push_back(RandomAny());
                            AddStraight(Code, 2);
                        }
                        Code.push_back(I(9, LoopCounter, LoopCounter, (uint32_t)-1));
                        const uint32_t Length = Body + (Inner ? 4 : 0) + 1;
                        static const uint32_t LoopOps[] = { 7, 5, 23, 21 };
                        Code.push_back(I(LoopOps[Rand(4)], LoopCounter, 0, (uint32_t)-(int32_t)(Length + 1)));
                        Code.push_back(RandomAny());
                    }
                    break;
                }
            }
            return Code;
        }

        void AddStraight(std::vector<uint32_t> & Code, uint32_t Count)
        {
            for (uint32_t i = 0; i < Count; i++)
            {
                Code.push_back(RandomAny());
            }
        }

        uint32_t RandomBranch(uint32_t Offset)
        {
            switch (Rand(6))
            {
            case 0: return I(4 + Rand(2), Source(), Source(), Offset);
            case 1: return I(20 + Rand(2), Source(), Source(), Offset);
            case 2: return I(Rand(2) ? 6 : 22, Source(), 0, Offset);
            case 3: return I(Rand(2) ? 7 : 23, Source(), 0, Offset);
            case 4:
                {
                    static const uint32_t Conditions[] = { 0, 1, 2, 3, 16, 17 };
                    return I(1, Source(), Conditions[Rand(6)], Offset);
                }
            }
            return 17u << 26 | 8 << 21 | Rand(4) << 16 | Offset;
        }

        void RandomState(CpuState & State, std::vector<uint8_t> & Data)
        {
            State = m_Before;
            for (int i = 1; i < 32; i++) { State.Gpr[i].UDW = RandomInteger(); }
            State.Gpr[DataPointer].DW = (int32_t)(DataStart + 0x800);
            State.Gpr[UncachedPointer].DW = (int32_t)(DataStart + 0x20000800);
            State.Gpr[HardwarePointer].DW = (int32_t)0xA4400000;
            State.Hi.UDW = RandomInteger();
            State.Lo.UDW = RandomInteger();
            for (int i = 0; i < 32; i++)
            {
                switch (Rand(3))
                {
                case 0: State.Fpr[i].UW[0] = RandomFloat(); State.Fpr[i].UW[1] = RandomFloat(); break;
                case 1: State.Fpr[i].UDW = RandomDouble(); break;
                default: State.Fpr[i].UDW = RandomInteger(); break;
                }
            }
            static const int32_t Modes[] = { FE_TONEAREST, FE_TOWARDZERO, FE_UPWARD, FE_DOWNWARD };
            const uint32_t Mode = Rand(2) ? 0 : Rand(4);
            State.Fpcr[31] = Mode | (Rand(2) ? FPCSR_C : 0);
            State.RoundingModel = Modes[Mode];
            State.Cp0[12] = STATUS_CU1 | (m_FullFpr ? STATUS_FR : 0);
            State.LLBit = Rand(2);
            Data.resize(DataBytes);
            for (uint8_t & Byte : Data) { Byte = (uint8_t)m_Random(); }
        }

        Result Execute(const CpuState & State, const std::vector<uint8_t> & Data, uint32_t EntryPC, bool Recompile)
        {
            uint8_t * DataMemory = g_MMU->Rdram() + (DataStart & 0x1FFFFFFF);
            Restore(State);
            memcpy(DataMemory, Data.data(), Data.size());
            g_Reg->m_PROGRAM_COUNTER = EntryPC;
            R4300iOp::m_NextInstruction = NORMAL;
            R4300iOp::m_TestTimer = false;
            *g_NextTimer = TimerStart;
            fesetround(State.RoundingModel);
            SljitHelpers::ForgetRounding();

            std::map<uint32_t, void(*)()> Blocks;
            uint8_t * const RecompStart = *g_RecompPos;
            int Steps = 0;
            for (; g_Reg->m_PROGRAM_COUNTER != CodeEnd && Steps < MaxSteps; Steps++)
            {
                if (!Recompile)
                {
                    CInterpreterCPU::ExecuteOps(g_System->CountPerOp());
                    continue;
                }
                const uint32_t PC = g_Reg->m_PROGRAM_COUNTER;
                if (PC < CodeStart || PC >= CodeStart + 0x2000)
                {
                    break;
                }
                auto Block = Blocks.find(PC);
                if (Block == Blocks.end())
                {
                    CCodeBlock CodeBlock(PC, *g_RecompPos);
                    CodeBlock.Compile();
                    Block = Blocks.emplace(PC, (void(*)())CodeBlock.CompiledLocation()).first;
                }
                SljitHelpers::Execute(Block->second);
            }
            *g_RecompPos = RecompStart;

            Result Output;
            Save(Output.State);
            Output.Data.assign(DataMemory, DataMemory + DataBytes);
            Output.Cycles = TimerStart - *g_NextTimer;
            Output.Finished = g_Reg->m_PROGRAM_COUNTER == CodeEnd;
            fesetround(FE_TONEAREST);
            SljitHelpers::ForgetRounding();
            return Output;
        }

        /*
         * An access that polls a register is patched to always take its cold
         * path, which then has to handle unaligned RDRAM like compiled code.
         */
        void CheckPatchedAccesses()
        {
            struct ACCESS
            {
                const char * Name;
                uint32_t Op, Register;
            };
            static const ACCESS Accesses[] = { { "LH", 33, 0x14 }, { "LW", 35, 0x14 }, { "LWU", 39, 0x14 }, { "LD", 55, 0x18 }, { "LWC1", 49, 0x14 }, { "SW", 43, 0x14 } };
            for (const ACCESS & Access : Accesses)
            {
                const std::vector<uint32_t> Code =
                {
                    I(9, HardwarePointer, 1, Access.Register),
                    I(9, DataPointer, 3, 0x101),
                    I(9, 0, 2, 2),
                    I(9, 0, 4, FaultRedirect::FaultsBeforePatch + 6),
                    I(Access.Op, 1, 6, 0),
                    I(9, 4, 4, (uint32_t)-1),
                    I(7, 4, 0, (uint32_t)-3),
                    0,
                    R(33, 3, 0, 1, 0),
                    I(9, 2, 2, (uint32_t)-1),
                    I(7, 2, 0, (uint32_t)-8),
                    0,
                };
                const std::string Name = std::string("patched ") + Access.Name;
                const Result Actual = Check(Code, Name);
                if (!Actual.Finished)
                {
                    fprintf(stderr, "sljit test: %s raised an exception, cause %X\n", Name.c_str(), Actual.State.Cp0[13]);
                    m_Failures[Name]++;
                }
            }
        }

        // The interpreter CPU still has to raise address errors
        void CheckStrictAlignment()
        {
            const bool CheckAlignment = R4300iOp::m_CheckAlignment;
            R4300iOp::m_CheckAlignment = true;
            for (uint32_t Op : { 33, 35, 37, 39, 41, 43, 48, 49, 53, 55, 56, 57, 61, 63 })
            {
                CpuState State;
                std::vector<uint8_t> Data;
                RandomState(State, Data);
                Restore(State);
                g_MMU->SW_VAddr(CodeStart, I(Op, DataPointer, 6, 1));
                g_Reg->m_PROGRAM_COUNTER = CodeStart;
                R4300iOp::m_NextInstruction = NORMAL;
                R4300iOp::m_TestTimer = false;
                *g_NextTimer = TimerStart;
                CInterpreterCPU::ExecuteOps(g_System->CountPerOp());

                const bool Store = Op == 41 || Op == 43 || Op >= 56;
                const uint32_t Cause = g_Reg->CAUSE_REGISTER;
                if (Cause != (uint32_t)(Store ? EXC_WADE : EXC_RADE) || g_Reg->BAD_VADDR_REGISTER != DataStart + 0x801)
                {
                    fprintf(stderr, "sljit test: opcode %u did not raise an address error, cause %X\n", Op, Cause);
                    m_Failures["strict alignment"]++;
                }
            }
            R4300iOp::m_CheckAlignment = CheckAlignment;
            R4300iOp::m_NextInstruction = NORMAL;
        }

        // Returns the result of the recompiler
        Result Check(const std::vector<uint32_t> & Code, const std::string & Name)
        {
            const uint32_t EntryPC = CodeStart + m_Offset;
            uint32_t PC = EntryPC;
            for (uint32_t Opcode : Code)
            {
                g_MMU->SW_VAddr(PC, Opcode);
                PC += 4;
            }
            g_MMU->SW_VAddr(PC, 0x08000000 | ((CodeEnd & 0x0FFFFFFF) >> 2));
            g_MMU->SW_VAddr(PC + 4, 0);

            m_FullFpr = !m_FullFpr;
            CpuState State;
            std::vector<uint8_t> Data;
            RandomState(State, Data);
            Result Expected = Execute(State, Data, EntryPC, false);
            Result Actual = Execute(State, Data, EntryPC, true);
            m_Offset = 0;

            std::string Difference;
            char Line[200];
            auto Report = [&](const char * What, int Index, uint64_t Before, uint64_t Interpreter, uint64_t Recompiler)
            {
                if (Interpreter != Recompiler)
                {
                    snprintf(Line, sizeof(Line), "    %s%d: %016llX -> interpreter %016llX recompiler %016llX\n", What, Index,
                        (unsigned long long)Before, (unsigned long long)Interpreter, (unsigned long long)Recompiler);
                    Difference += Line;
                }
            };
            for (int i = 0; i < 32; i++) { Report("r", i, State.Gpr[i].UDW, Expected.State.Gpr[i].UDW, Actual.State.Gpr[i].UDW); }
            for (int i = 0; i < 32; i++) { Report("f", i, State.Fpr[i].UDW, Expected.State.Fpr[i].UDW, Actual.State.Fpr[i].UDW); }
            Report("hi", 0, State.Hi.UDW, Expected.State.Hi.UDW, Actual.State.Hi.UDW);
            Report("lo", 0, State.Lo.UDW, Expected.State.Lo.UDW, Actual.State.Lo.UDW);
            Report("fcr", 31, State.Fpcr[31], Expected.State.Fpcr[31], Actual.State.Fpcr[31]);
            Report("rounding", 0, State.RoundingModel, Expected.State.RoundingModel, Actual.State.RoundingModel);
            Report("cycles", 0, 0, Expected.Cycles, Actual.Cycles);
            Report("finished", 0, 0, Expected.Finished, Actual.Finished);
            for (int i = 0; i < 32; i++)
            {
                // Random and Count follow the timer, which is compared above
                if (i != 1 && i != 9) { Report("cp0_", i, State.Cp0[i], Expected.State.Cp0[i], Actual.State.Cp0[i]); }
            }
            for (uint32_t i = 0; i < DataBytes; i += 8)
            {
                uint64_t Values[3];
                memcpy(&Values[0], &Data[i], 8);
                memcpy(&Values[1], &Expected.Data[i], 8);
                memcpy(&Values[2], &Actual.Data[i], 8);
                Report("memory", i, Values[0], Values[1], Values[2]);
            }

            if (!Difference.empty() && m_Failures[Name]++ < 2)
            {
                fprintf(stderr, "sljit test: %s differs, rounding %X, FR %d\n", Name.c_str(), State.RoundingModel, (State.Cp0[12] & STATUS_FR) != 0);
                for (size_t i = 0; i < Code.size(); i++)
                {
                    fprintf(stderr, "    %08X: %08X %s\n", (uint32_t)(EntryPC + i * 4), Code[i], R4300iOpcodeName(Code[i], (uint32_t)(EntryPC + i * 4)));
                }
                if (Code.size() == 1)
                {
                    const OPCODE Opcode = { Code[0] };
                    fprintf(stderr, "    rs %016llX rt %016llX fs %016llX ft %016llX\n", (unsigned long long)State.Gpr[Opcode.rs].UDW, (unsigned long long)State.Gpr[Opcode.rt].UDW,
                        (unsigned long long)State.Fpr[Opcode.fs].UDW, (unsigned long long)State.Fpr[Opcode.ft].UDW);
                }
                fputs(Difference.c_str(), stderr);
            }
            return Actual;
        }

        std::mt19937_64 m_Random;
        std::map<std::string, int> m_Failures;
        CpuState m_Before;
        uint32_t m_Offset = 0;
        bool m_FullFpr = false;
    };
}

void SljitSelfTest()
{
    const char * Setting = getenv("LUNA_SLJIT_TEST");
    if (Setting == nullptr)
    {
        return;
    }
    const double Seconds = atof(Setting);
    const char * Comma = strchr(Setting, ',');
    const uint64_t Seed = Comma != nullptr ? strtoull(Comma + 1, nullptr, 0) : std::random_device()();
    fprintf(stderr, "sljit test: seed %llu\n", (unsigned long long)Seed);
    const int Failures = CTester(Seed).Run(Seconds);
    _exit(Failures == 0 ? 0 : 4);
}

#endif
