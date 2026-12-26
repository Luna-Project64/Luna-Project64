#include "stdafx.h"
#include "UnwindInfo.h"

#if defined(_WIN32) && defined(_M_X64) && !defined(DOWS)

#include "SljitRecompilerOps.h"
#include <Common/MemoryManagement.h>

#include <string.h>
#include <vector>
#include <windows.h>

namespace
{
    // Layout defined by the x64 ABI of Windows, not declared in its headers
    struct UNWIND_CODE_ENTRY
    {
        uint8_t PrologOffset;
        uint8_t Operation : 4;
        uint8_t Info : 4;
    };

    struct UNWIND_HEADER
    {
        uint8_t Version : 3;
        uint8_t Flags : 5;
        uint8_t PrologSize;
        uint8_t CodeCount;
        uint8_t FrameRegister : 4;
        uint8_t FrameOffset : 4;
    };

    struct FUNCTION_INFO
    {
        RUNTIME_FUNCTION Function;
        UNWIND_HEADER Header;
        UNWIND_CODE_ENTRY Codes[16];
    };
    static_assert(sizeof(FUNCTION_INFO) <= UnwindInfo::Size, "Unwind information does not fit");

    constexpr uint8_t OperationPush = 0;
    constexpr uint8_t OperationAllocSmall = 2;
    constexpr uint32_t MaxAllocSmall = 128;

    /*
     * SLJIT does not tell which registers it saves and how much stack it uses,
     * so read it from a prologue: pushes, moves, sub rsp, imm8
     */
    bool ReadPrologue(const uint8_t * Code, size_t CodeSize, FUNCTION_INFO & Info)
    {
        std::vector<uint8_t> Pushed;
        size_t Pos = 0;
        while (Pos + 2 <= CodeSize)
        {
            const bool Extended = Code[Pos] == 0x41;
            const uint8_t Opcode = Code[Pos + (Extended ? 1 : 0)];
            if ((Opcode & 0xF8) != 0x50)
            {
                break;
            }
            Pushed.push_back((Opcode & 7) | (Extended ? 8 : 0));
            Pos += Extended ? 2 : 1;
        }

        constexpr uint8_t SubRsp[] = { 0x48, 0x83, 0xEC };
        constexpr size_t MaxMoveBytes = 16;
        const size_t MovesEnd = Pos + MaxMoveBytes;
        while (Pos < MovesEnd && Pos + sizeof(SubRsp) < CodeSize && memcmp(Code + Pos, SubRsp, sizeof(SubRsp)) != 0)
        {
            Pos++;
        }
        if (Pos == MovesEnd || Pos + sizeof(SubRsp) >= CodeSize)
        {
            return false;
        }
        const uint32_t Alloc = Code[Pos + sizeof(SubRsp)];
        if (Alloc < 8 || Alloc > MaxAllocSmall || Alloc % 8 != 0 || Pushed.size() + 1 > sizeof(Info.Codes) / sizeof(Info.Codes[0]))
        {
            return false;
        }

        /*
         * The entry covers many blocks, so the offsets can't tell how much of
         * the prologue has run. No prologue faults or calls anything, so all
         * of it always has: a size of zero says so.
         */
        Info.Header.Version = 1;
        Info.Header.CodeCount = (uint8_t)(Pushed.size() + 1);
        Info.Codes[0].Operation = OperationAllocSmall;
        Info.Codes[0].Info = (Alloc - 8) / 8;
        for (size_t i = 0; i < Pushed.size(); i++)
        {
            Info.Codes[i + 1].Operation = OperationPush;
            Info.Codes[i + 1].Info = Pushed[Pushed.size() - 1 - i];
        }
        return true;
    }

    bool GeneratePrologue(uint8_t * Code, size_t CodeSize, size_t & GeneratedSize)
    {
        sljit_compiler * Compiler = sljit_create_compiler(nullptr);
        if (Compiler == nullptr)
        {
            return false;
        }
        CSljitRecompilerOps::EmitEnter(Compiler);
        sljit_emit_return_void(Compiler);
        sljit_generate_code_buffer Buffer = { Code, (sljit_uw)CodeSize, 0 };
        const bool Generated = sljit_generate_code(Compiler, SLJIT_GENERATE_CODE_BUFFER, &Buffer) == Code;
        GeneratedSize = sljit_get_generated_code_size(Compiler);
        sljit_free_compiler(Compiler);
        return Generated;
    }
}

bool UnwindInfo::Register(uint8_t * Code, size_t CodeSize)
{
    constexpr size_t MaxPrologueCode = 0x1000;

    FUNCTION_INFO * Info = (FUNCTION_INFO *)CommitMemory(Code + CodeSize, Size, MEM_READWRITE);
    size_t GeneratedSize = 0;
    if (Info == nullptr || !GeneratePrologue(Code, MaxPrologueCode, GeneratedSize) || !ReadPrologue(Code, GeneratedSize, *Info))
    {
        return false;
    }
    Info->Function.BeginAddress = 0;
    Info->Function.EndAddress = (DWORD)CodeSize;
    Info->Function.UnwindData = (DWORD)(CodeSize + offsetof(FUNCTION_INFO, Header));
    return RtlAddFunctionTable(&Info->Function, 1, (DWORD64)Code) != FALSE;
}

void UnwindInfo::Unregister(uint8_t * Code, size_t CodeSize)
{
    RtlDeleteFunctionTable(&((FUNCTION_INFO *)(Code + CodeSize))->Function);
}

#else

bool UnwindInfo::Register(uint8_t * /*Code*/, size_t /*CodeSize*/)
{
    return true;
}

void UnwindInfo::Unregister(uint8_t * /*Code*/, size_t /*CodeSize*/)
{
}

#endif
