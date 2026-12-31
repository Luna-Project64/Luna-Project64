#pragma once
#include <array>
#include <Common/md5.h>
#include <Project64-core/N64System/Recompiler/RecompilerOps.h>
#include <Project64-core/N64System/Recompiler/CodeSection.h>

// The first opcodes of a block, to detect that they changed
using MemSnapshot = std::array<uint8_t, 16>;

class CCodeBlock
{
public:
    CCodeBlock(uint32_t VAddrEnter, uint8_t * CompiledLocation);
    ~CCodeBlock();

    bool Compile();

    uint32_t    VAddrEnter() const { return m_VAddrEnter; }
    uint32_t    VAddrFirst() const { return m_VAddrFirst; }
    uint32_t    VAddrLast()  const { return m_VAddrLast; }
    uint8_t *   CompiledLocation() const { return m_CompiledLocation; }
    uint8_t *   CompiledLocationEnd() const { return m_CompiledLocationEnd; }
    int32_t     NoOfSections() const { return (int32_t)m_Sections.size() - 1; }
    const CCodeSection & EnterSection() const { return *m_EnterSection; }
    const MD5Digest & Hash() const { return m_Hash; }
    CRecompilerOps *& RecompilerOps() { return m_RecompilerOps; }
    void SetVAddrFirst(uint32_t VAddr) { m_VAddrFirst = VAddr; }
    void SetVAddrLast(uint32_t VAddr) { m_VAddrLast = VAddr; }

    CCodeSection * ExistingSection(uint32_t Addr) { return m_EnterSection->ExistingSection(Addr, NextTest()); }
    bool SectionAccessible(uint32_t m_SectionID) { return m_EnterSection->SectionAccessible(m_SectionID, NextTest()); }

    const MemSnapshot & MemContents() const { return m_MemContents; }
    const void * MemLocation() const { return m_MemLocation; }

    uint32_t NextTest();

private:
    CCodeBlock();
    CCodeBlock(const CCodeBlock&);
    CCodeBlock& operator=(const CCodeBlock&);

    bool AnalyseBlock();

    bool CreateBlockLinkage(CCodeSection * EnterSection);
    void DetermineLoops();
    void LogSectionInfo();
    bool SetSection(CCodeSection * & Section, CCodeSection * CurrentSection, uint32_t TargetPC, bool LinkAllowed, uint32_t CurrentPC);
    bool AnalyzeInstruction(uint32_t PC, uint32_t & TargetPC, uint32_t & ContinuePC, bool & LikelyBranch, bool & IncludeDelaySlot,
        bool & EndBlock, bool & PermLoop);

    uint32_t           m_VAddrEnter;
    uint32_t           m_VAddrFirst;       // The address of the first opcode in the block
    uint32_t           m_VAddrLast;        // The address of the first opcode in the block
    uint8_t*           m_CompiledLocation; // What address is this compiled at?
    uint8_t*           m_CompiledLocationEnd; // What address is this compiled at?

    typedef std::map<uint32_t, CCodeSection *> SectionMap;
    typedef std::list<CCodeSection *>      SectionList;

    SectionMap       m_SectionMap;
    SectionList      m_Sections;
    CCodeSection   * m_EnterSection;
    int32_t          m_Test;
    MD5Digest        m_Hash;
    MemSnapshot      m_MemContents;
    const void *     m_MemLocation;
    CRecompilerOps * m_RecompilerOps;
};
