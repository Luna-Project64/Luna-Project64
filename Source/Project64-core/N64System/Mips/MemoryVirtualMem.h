#pragma once
#include <Project64-core/N64System/Mips/MemoryVirtualMem.h>
#include "TranslateVaddr.h"
#include <Project64-core/N64System/LowMemory.h>
#include <Project64-core/N64System/StateRegion.h>
#include <Project64-core/N64System/Recompiler/RecompilerOps.h>
#include <Project64-core/N64System/Interpreter/InterpreterOps.h>
#include <Project64-core/N64System/Mips/PifRam.h>
#include <Project64-core/N64System/Mips/FlashRam.h>
#include <Project64-core/N64System/Mips/Sram.h>
#include <Project64-core/N64System/Mips/Dma.h>

#include <optional>
#include <vector>

#ifdef __arm__
#include <sys/ucontext.h>
#endif

#ifndef _WIN32
#include <signal.h>
// siginfo_t
#endif

/*
* TODO:  Have address translation functions here?
* `return` either the translated address or the mask to XOR by?
*
* This will help us gradually be able to port Project64 to big-endian CPUs.
* Currently it is written to assume 32-bit little-endian, like so:
*
* 0xAABBCCDD EEFFGGHH --> 0xDDCCBBAA HHGGFFEE
*   GPR bits[63..0]         b1b2b3b4 b5b6b7b8
*/

#if defined(__i386__) || defined(_M_IX86) || (defined(DOWS) && !defined(_M_ARM64))
class CX86RecompilerOps;
#elif defined(__arm__) || defined(_M_ARM)
class CArmRecompilerOps;
#endif

class CMipsMemoryVM :
    public CTransVaddr,
    private R4300iOp,
    private CPifRam,
    private CFlashram,
    private CSram,
    private CDMA
{
public:
    CMipsMemoryVM(bool SavesReadOnly, CStateRegion & State);
    ~CMipsMemoryVM();

    static void ReserveMemory();
    static void FreeReservedMemory();

    bool   Initialize(bool SyncSystem);
    void   Reset(bool EraseMemory);

    uint8_t * Rdram();
    uint32_t  RdramSize();
    uint8_t * Dmem();
    uint8_t * Imem();
    uint8_t * PifRam();

    CSram * GetSram();
    CFlashram * GetFlashram();

    bool  LB_VAddr(uint32_t VAddr, uint8_t & Value);
    bool  LH_VAddr(uint32_t VAddr, uint16_t & Value);
    bool  LW_VAddr(uint32_t VAddr, uint32_t & Value);
    bool  LD_VAddr(uint32_t VAddr, uint64_t & Value);

    bool  LB_PAddr(uint32_t PAddr, uint8_t & Value);
    bool  LH_PAddr(uint32_t PAddr, uint16_t & Value);
    bool  LW_PAddr(uint32_t PAddr, uint32_t & Value);
    bool  LD_PAddr(uint32_t PAddr, uint64_t & Value);

    bool  SB_VAddr(uint32_t VAddr, uint8_t Value);
    bool  SH_VAddr(uint32_t VAddr, uint16_t Value);
    bool  SW_VAddr(uint32_t VAddr, uint32_t Value);
    bool  SD_VAddr(uint32_t VAddr, uint64_t Value);

    bool  SB_PAddr(uint32_t PAddr, uint8_t Value);
    bool  SH_PAddr(uint32_t PAddr, uint16_t Value);
    bool  SW_PAddr(uint32_t PAddr, uint32_t Value);
    bool  SD_PAddr(uint32_t PAddr, uint64_t Value);

    int32_t   MemoryFilter(uint32_t dwExptCode, void * lpExceptionPointer);
    void  UpdateFieldSerration(uint32_t interlaced);
#if !defined(_WIN32) && !defined(DOWS)
    static bool SetupSegvHandler(void);
    static void segv_handler(int signal, siginfo_t *siginfo, void *sigcontext);
#endif

    // Protect the memory from being written to
    void  ProtectMemory(uint32_t StartVaddr, uint32_t EndVaddr);
    void  UnProtectMemory(uint32_t StartVaddr, uint32_t EndVaddr);

    // Functions for TLB notification
    void TLB_Mapped(uint32_t VAddr, uint32_t Len, uint32_t PAddr, bool bReadOnly);
    void TLB_Unmaped(uint32_t Vaddr, uint32_t Len);

    // CTransVaddr interface
    bool TranslateVaddr(uint32_t VAddr, uint32_t &PAddr) const;
    bool ValidVaddr(uint32_t VAddr) const;
    bool VAddrToRealAddr(uint32_t VAddr, void * &RealAddress) const;

    // Labels
    const char * LabelName(uint32_t Address) const;

private:
    CMipsMemoryVM();
    CMipsMemoryVM(const CMipsMemoryVM &);
    CMipsMemoryVM & operator=(const CMipsMemoryVM &);

#if defined(__i386__) || defined(_M_IX86) || (defined(DOWS) && !defined(_M_ARM64))
    friend class CX86RecompilerOps;
#elif defined(__arm__) || defined(_M_ARM)
    friend class CArmRegInfo;
    friend class CArmRecompilerOps;
#endif

    static void CALL RdramChanged(CMipsMemoryVM * _this);
    static void ChangeSpStatus();
    static void ChangeMiIntrMask();

#if defined(_M_ARM64)
public:
#endif
    bool LB_NonMemory(uint32_t PAddr, uint32_t * Value, bool SignExtend);
    bool LH_NonMemory(uint32_t PAddr, uint32_t * Value, bool SignExtend);
    bool LW_NonMemory(uint32_t PAddr, uint32_t * Value);

    bool SB_NonMemory(uint32_t PAddr, uint8_t Value);
    bool SH_NonMemory(uint32_t PAddr, uint16_t Value);
    bool SW_NonMemory(uint32_t PAddr, uint32_t Value);
#if defined(_M_ARM64)
private:
#endif

    static void Load32RDRAMRegisters(void);
    static void Load32SPRegisters(void);
    static void Load32DPCommand(void);
    static void Load32MIPSInterface(void);
    static void Load32VideoInterface(void);
    static void Load32AudioInterface(void);
    static void Load32PeripheralInterface(void);
    static void Load32RDRAMInterface(void);
    static void Load32SerialInterface(void);
    static void Load32CartridgeDomain1Address1(void);
    static void Load32CartridgeDomain1Address3(void);
    static void Load32CartridgeDomain2Address1(void);
    static void Load32CartridgeDomain2Address2(void);
    static void Load32PifRam(void);
    static void Load32Rom(void);

    static void Write32RDRAMRegisters(void);
    static void Write32SPRegisters(void);
    static void Write32DPCommandRegisters(void);
    static void Write32MIPSInterface(void);
    static void Write32VideoInterface(void);
    static void Write32AudioInterface(void);
    static void Write32PeripheralInterface(void);
    static void Write32RDRAMInterface(void);
    static void Write32SerialInterface(void);
    static void Write32CartridgeDomain2Address1(void);
    static void Write32CartridgeDomain2Address2(void);
    static void Write32PifRam(void);

#if defined(__i386__) || defined(_M_IX86) || (defined(DOWS) && !defined(_M_ARM64))

    typedef struct _X86_CONTEXT
    {
        uint32_t * Edi;
        uint32_t * Esi;
        uint32_t * Ebx;
        uint32_t * Edx;
        uint32_t * Ecx;
        uint32_t * Eax;
        uint32_t * Eip;
        uint32_t * Esp;
        uint32_t * Ebp;
    } X86_CONTEXT;

    static bool FilterX86Exception(uint32_t MemAddress, X86_CONTEXT & context);
#endif
#if defined(__i386__) || defined(_M_X64)

    typedef struct _AMD64_CONTEXT
    {
        uint64_t* Rdi;
        uint64_t* Rsi;
        uint64_t* Rbx;
        uint64_t* Rdx;
        uint64_t* Rcx;
        uint64_t* Rax;
        uint64_t* Rip;
        uint64_t* Rsp;
        uint64_t* Rbp;

		uint64_t* R8;
		uint64_t* R9;
		uint64_t* R10;
		uint64_t* R11;
		uint64_t* R12;
		uint64_t* R13;
		uint64_t* R14;
        uint64_t* R15;

        uint8_t* Xmm[16];
    } AMD64_CONTEXT;

    static bool FilterAMD64Exception(uint64_t MemAddress, AMD64_CONTEXT& context);
    static bool LocateAMD64Register(const AMD64_CONTEXT & context, uint8_t index, uint64_t *& slot, unsigned & bits, unsigned & shift);
    static bool ReadAMD64Register(const AMD64_CONTEXT & context, uint8_t index, uint64_t & value);
    static bool WriteAMD64Register(const AMD64_CONTEXT & context, uint8_t index, uint64_t value);
#endif
#if defined(_M_ARM64)
    static bool FilterArm64Exception(uint64_t MemAddress, struct _ARM64_NT_CONTEXT * Context);
#endif
#ifdef __arm__
    static void DumpArmExceptionInfo(uint32_t MemAddress, mcontext_t & context);
    static bool FilterArmException(uint32_t MemAddress, mcontext_t & context);
#endif

    // Memory locations
    static uint8_t   * m_Reserve1, *m_Reserve2;
    uint8_t          * m_RDRAM, *m_DMEM, *m_IMEM;
    uint32_t         m_AllocatedRdramSize;

    struct CommitedMemory
    {
        uint8_t * Address;
        size_t Size;
    };
    std::vector<CommitedMemory> m_CommitedMemoryList;
    std::optional<CommitedMemory> m_RdramCommitedMemory;

    // ROM information
    bool          m_RomMapped;
    uint8_t *     m_Rom;
    uint32_t      m_RomSize;
    bool          m_RomWrittenTo;
    uint32_t      m_RomWroteValue;

    // DDRom information
    bool          m_DDRomMapped;
    uint8_t *     m_DDRom;
    uint32_t      m_DDRomSize;

    //Current half line
    void UpdateHalfLine();
    CLowObject<uint32_t, LowTag::HalfLine> m_HalfLineStorage;
    uint32_t       & m_HalfLine;
    uint32_t         m_HalfLineCheck;
    uint32_t         m_FieldSerration;

    // Initializing and resetting information about the memory system
    void FreeMemory();

    mutable char m_strLabelName[100];

    // Big look up table to quickly translate the TLB to real memory addresses
    TLB_MAP_ENTRY * m_TLB_ReadMap;
    TLB_MAP_ENTRY * m_TLB_WriteMap;
    CStateRegion & m_State;

    static uint8_t * TlbHostAddress(TLB_MAP_ENTRY Map, uint32_t VAddr) { return (uint8_t *)(uintptr_t)(TLB_MAP_ENTRY)(Map + VAddr); }
    static TLB_MAP_ENTRY TlbMapEntry(const uint8_t * Host, uint32_t VAddr) { return (TLB_MAP_ENTRY)(uintptr_t)Host - VAddr; }

    static uint32_t & m_MemLookupAddress;
    static MIPS_DWORD & m_MemLookupValue;
    static bool m_MemLookupValid;
    static uint32_t & RegModValue;
};
