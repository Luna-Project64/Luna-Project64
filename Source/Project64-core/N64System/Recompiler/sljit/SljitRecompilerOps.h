#pragma once

#include <Project64-core/N64System/Recompiler/RecompilerOps.h>
#include <Project64-core/Settings/DebugSettings.h>
#include <Project64-core/Settings/N64SystemSettings.h>
#include <Project64-core/Settings/RecompilerSettings.h>
#include "SljitLir.h"

#include <functional>
#include <map>
#include <vector>

class CSljitRecompilerOps :
    public CRecompilerOps,
    private CDebugSettings,
    private CN64SystemSettings,
    private CRecompilerSettings
{
public:
    CSljitRecompilerOps() = default;
    ~CSljitRecompilerOps();

    // Trap functions
    void Compile_TrapCompare(TRAP_COMPARE CompareType);

    // Branch functions
    void Compile_Branch(BRANCH_COMPARE CompareType, BRANCH_TYPE BranchType, bool Link);
    void Compile_BranchLikely(BRANCH_COMPARE CompareType, bool Link);

    //  Opcode functions
    void J();
    void JAL();
    void ADDI();
    void ADDIU();
    void SLTI();
    void SLTIU();
    void ANDI();
    void ORI();
    void XORI();
    void LUI();
    void DADDIU();
    void LDL();
    void LDR();
    void LB();
    void LH();
    void LWL();
    void LW();
    void LBU();
    void LHU();
    void LWR();
    void LWU();
    void SB();
    void SH();
    void SWL();
    void SW();
    void SWR();
    void SDL();
    void SDR();
    void CACHE();
    void LL();
    void LWC1();
    void LDC1();
    void LD();
    void SC();
    void SWC1();
    void SDC1();
    void SD();

    // R4300i opcodes: Special
    void SPECIAL_SLL();
    void SPECIAL_SRL();
    void SPECIAL_SRA();
    void SPECIAL_SLLV();
    void SPECIAL_SRLV();
    void SPECIAL_SRAV();
    void SPECIAL_JR();
    void SPECIAL_JALR();
    void SPECIAL_SYSCALL();
    void SPECIAL_MFLO();
    void SPECIAL_MTLO();
    void SPECIAL_MFHI();
    void SPECIAL_MTHI();
    void SPECIAL_DSLLV();
    void SPECIAL_DSRLV();
    void SPECIAL_DSRAV();
    void SPECIAL_MULT();
    void SPECIAL_MULTU();
    void SPECIAL_DIV();
    void SPECIAL_DIVU();
    void SPECIAL_DMULT();
    void SPECIAL_DMULTU();
    void SPECIAL_DDIV();
    void SPECIAL_DDIVU();
    void SPECIAL_ADD();
    void SPECIAL_ADDU();
    void SPECIAL_SUB();
    void SPECIAL_SUBU();
    void SPECIAL_AND();
    void SPECIAL_OR();
    void SPECIAL_XOR();
    void SPECIAL_NOR();
    void SPECIAL_SLT();
    void SPECIAL_SLTU();
    void SPECIAL_DADD();
    void SPECIAL_DADDU();
    void SPECIAL_DSUB();
    void SPECIAL_DSUBU();
    void SPECIAL_DSLL();
    void SPECIAL_DSRL();
    void SPECIAL_DSRA();
    void SPECIAL_DSLL32();
    void SPECIAL_DSRL32();
    void SPECIAL_DSRA32();

    // COP0 functions
    void COP0_MF();
    void COP0_DMF();
    void COP0_MT();
    void COP0_DMT();

    // COP0 CO functions
    void COP0_CO_TLBR();
    void COP0_CO_TLBWI();
    void COP0_CO_TLBWR();
    void COP0_CO_TLBP();
    void COP0_CO_ERET();

    // COP1 functions
    void COP1_MF();
    void COP1_DMF();
    void COP1_CF();
    void COP1_MT();
    void COP1_DMT();
    void COP1_CT();

    // COP1: S functions
    void COP1_S_ADD();
    void COP1_S_SUB();
    void COP1_S_MUL();
    void COP1_S_DIV();
    void COP1_S_ABS();
    void COP1_S_NEG();
    void COP1_S_SQRT();
    void COP1_S_MOV();
    void COP1_S_ROUND_L();
    void COP1_S_TRUNC_L();
    void COP1_S_CEIL_L();
    void COP1_S_FLOOR_L();
    void COP1_S_ROUND_W();
    void COP1_S_TRUNC_W();
    void COP1_S_CEIL_W();
    void COP1_S_FLOOR_W();
    void COP1_S_CVT_D();
    void COP1_S_CVT_W();
    void COP1_S_CVT_L();
    void COP1_S_CMP();

    // COP1: D functions
    void COP1_D_ADD();
    void COP1_D_SUB();
    void COP1_D_MUL();
    void COP1_D_DIV();
    void COP1_D_ABS();
    void COP1_D_NEG();
    void COP1_D_SQRT();
    void COP1_D_MOV();
    void COP1_D_ROUND_L();
    void COP1_D_TRUNC_L();
    void COP1_D_CEIL_L();
    void COP1_D_FLOOR_L();
    void COP1_D_ROUND_W();
    void COP1_D_TRUNC_W();
    void COP1_D_CEIL_W();
    void COP1_D_FLOOR_W();
    void COP1_D_CVT_S();
    void COP1_D_CVT_W();
    void COP1_D_CVT_L();
    void COP1_D_CMP();

    // COP1: W functions
    void COP1_W_CVT_S();
    void COP1_W_CVT_D();

    // COP1: L functions
    void COP1_L_CVT_S();
    void COP1_L_CVT_D();

    // Other functions
    void UnknownOpcode();

    void EnterCodeBlock();
    void ExitCodeBlock();
    void CompileExitCode();
    void CompileCop1Test();
    void CompileInPermLoop(CRegInfo & RegSet, uint32_t ProgramCounter);
    void SyncRegState(const CRegInfo & SyncTo);
    void CompileExit(uint32_t JumpPC, uint32_t TargetPC, CRegInfo &ExitRegSet, CExitInfo::EXIT_REASON reason);
    void CompileSystemCheck(uint32_t TargetPC, const CRegInfo & RegSet);
    CRegInfo & GetRegWorkingSet(void);
    void SetRegWorkingSet(const CRegInfo & RegInfo);
    bool InheritParentInfo();
    void LinkJump(CJumpInfo & JumpInfo, uint32_t SectionID = -1, uint32_t FromSectionID = -1);
    void JumpToSection(CCodeSection * Section);
    void JumpToUnknown(CJumpInfo * JumpInfo);
    void SetCurrentPC(uint32_t ProgramCounter);
    uint32_t GetCurrentPC(void);
    void SetCurrentSection(CCodeSection * section);
    void SetNextStepType(STEP_TYPE StepType);
    STEP_TYPE GetNextStepType(void);
    const OPCODE & GetOpcode(void) const;
    void PreCompileOpcode(void);
    void PostCompileOpcode(void);
    void UpdateCounters(CRegInfo & RegSet, bool CheckTimer, bool ClearValues = false);
    void CompileExecuteBP(void);
    void CompileExecuteDelaySlotBP(void);

private:
    CSljitRecompilerOps(const CSljitRecompilerOps &);
    CSljitRecompilerOps & operator=(const CSljitRecompilerOps &);

    struct Operand
    {
        sljit_s32 Reg;
        sljit_sw Value;
    };

    enum class Known
    {
        No,
        Taken,
        NotTaken,
    };

    enum class Access
    {
        Read,
        Write,
    };

    struct MemoryAccess
    {
        sljit_jump * NoTlbEntry;
        sljit_label * NoTlbEntryEnd;
        sljit_label * Instruction;
        sljit_label * SecondInstruction;
        Operand Address;
        Operand Shift;
    };

    struct FaultEntry
    {
        sljit_label * Instruction;
        sljit_label * ColdPath;
        sljit_label * BranchEnd;
    };

    static Operand Imm(sljit_sw Value) { return { SLJIT_IMM, Value }; }
    static Operand Host(sljit_s32 Reg) { return { Reg, 0 }; }
    static Operand State(const void * Member);

    // N64 general purpose registers
    Operand Src(uint32_t Reg);
    sljit_s32 Dest(uint32_t Reg);
    void Commit(uint32_t Reg, sljit_s32 HostReg);
    void CommitSigned32(uint32_t Reg, sljit_s32 HostReg);

    // Register cache
    typedef CRegInfo::Bank Bank;
    static sljit_s32 HostReg(Bank Type, size_t Slot);
    size_t Allocate(Bank Type, uint32_t Reg);
    void StoreSlot(const CRegInfo & RegSet, Bank Type, size_t Slot);
    void LoadSlot(const CRegInfo & RegSet, Bank Type, size_t Slot);
    void MoveSlot(Bank Type, size_t To, size_t From);
    void DropStackPointer();
    void EmitStackPointer(sljit_s32 HostReg, Operand Register);
    void StoreDirty(const CRegInfo & RegSet);
    void WriteBack(CRegInfo & RegSet);
    void DropClobbered(uint32_t WrittenReg);
    void ReloadClobbered(const CRegInfo & RegSet, uint32_t WrittenReg);
    static bool CanLinkDirectly(const CRegInfo & From, const CRegInfo & To);
    void SyncWorkingSet(const CRegInfo & To, uint32_t TargetPC);
    CRegInfo LoopRegisters(const CRegInfo & Enter, uint32_t LastPC) const;

    // N64 floating point registers. Temp or R3 gets clobbered.
    Operand FprMemory(uint32_t Reg, bool Double, sljit_s32 Temp);
    Operand FprSrc(uint32_t Reg, bool Double, sljit_s32 Temp = SLJIT_R1);
    void FprSources(Operand & Source1, Operand & Source2, bool Double);
    sljit_s32 FprDest(uint32_t Reg, bool Double);
    void FprCommit(uint32_t Reg, bool Double, sljit_s32 HostReg);
    void FprToHost(sljit_s32 HostReg, uint32_t Reg, bool Double);
    void HostToFpr(uint32_t Reg, bool Double, sljit_s32 HostReg);
    void Convert(sljit_s32 Op, bool FromDouble, bool ToDouble);
    void ConvertInteger(sljit_s32 Op, bool FromDouble, bool ToDouble);

    void Op1(sljit_s32 Op, Operand Dst, Operand Source);
    void Op2(sljit_s32 Op, Operand Dst, Operand Source1, Operand Source2);
    void Fop1(sljit_s32 Op, Operand Dst, Operand Source);
    void Fop2(sljit_s32 Op, Operand Dst, Operand Source1, Operand Source2);
    void Call(sljit_s32 ArgTypes, sljit_sw Function);
    sljit_jump * Jump(sljit_s32 Type);
    sljit_jump * Compare(sljit_s32 Type, Operand Source1, Operand Source2);
    void SetHere(sljit_jump * Jump);

    void Alu32(sljit_s32 Op, uint32_t Reg, Operand Source1, Operand Source2);
    void Alu64(sljit_s32 Op, uint32_t Reg, Operand Source1, Operand Source2);
    void SetIfLess(uint32_t Reg, Operand Source1, Operand Source2, bool Signed);
    void Multiply32(sljit_s32 Extend);
    void Multiply64(sljit_s32 Op);
    void Divide(sljit_s32 Op, bool Is32Bit, bool Signed);

    bool InDelaySlot() const;
    uint32_t PendingCycles() const;
    uint32_t BranchTarget() const;
    bool AtPageEnd() const { return (m_CompilePC & 0xFFC) == 0xFFC; }

    void FlushCycles(CRegInfo & RegSet);
    void EmitExit(uint32_t PC);
    void EmitTimerCheck(uint32_t TargetPC);
    void EmitPermLoop(uint32_t PC);
    void CallInterpreter(OPCODE Opcode, uint32_t PC, uint32_t Cycles, uint32_t Flags);
    void Interpret(uint32_t Flags = 0);
    void InterpretExactTimer();
    uint32_t DelaySlotFlags() const;
    void ReturnIfSet();

    // Leaves the host address in SLJIT_R0, clobbers SLJIT_R1
    MemoryAccess EmitAddress(Access Type, uint32_t Swizzle);
    void PrepareAddress();
    void LoadUnaligned(bool Left);
    void StoreUnaligned(bool Left);
    void AddColdAccess(const MemoryAccess & Memory, const CRegInfo & Before, uint32_t LoadedReg);
    bool InterpretMemory(Access Type) const;
    void Load(sljit_s32 Op, uint32_t Swizzle);
    void Store(sljit_s32 Op, uint32_t Swizzle);

    static bool IsPermLoop(uint32_t PC, OPCODE Opcode);
    static bool IsPermLoopAtBranch(uint32_t PC, OPCODE Opcode);
    static Known KnownResult(BRANCH_COMPARE CompareType, OPCODE Opcode);
    sljit_s32 EmitCondition(BRANCH_COMPARE CompareType);
    void EmitOverflow(uint32_t Flags);
    void EmitTakenJump(uint32_t TargetPC, OPCODE Opcode);
    void EmitLink(uint32_t Reg);
    void FinishJump();

    void Arithmetic(sljit_s32 Op, bool Double, bool TwoSources);
    void SquareRoot(bool Double);
    void Move(bool Double);
    void ToWord(bool Double, bool Truncate);
    void CompareFloat(bool Double);

    STEP_TYPE m_NextInstruction = NORMAL;
    uint32_t m_CompilePC = 0;
    OPCODE m_Opcode = {};
    CRegInfo m_RegWorkingSet;
    CCodeSection * m_Section = nullptr;

    bool m_EarlyCondition = false;
    bool m_EarlyTarget = false;
    bool m_JumpTestsTimer = false;

    bool m_CacheRegisters = false;
    sljit_compiler * m_Compiler = nullptr;
    std::map<const CCodeSection *, sljit_label *> m_SectionLabels;
    std::vector<sljit_jump *> m_ExitJumps;
    std::vector<std::function<void()>> m_ColdPaths;
    std::vector<FaultEntry> m_FaultEntries;
};
