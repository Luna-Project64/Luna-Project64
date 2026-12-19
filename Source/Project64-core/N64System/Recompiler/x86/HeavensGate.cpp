#include "stdafx.h"
#include "HeavensGate.h"

#if defined(DOWS)

#include <Project64-core/N64System/LowMemory.h>
#include <string.h>
#include <unordered_map>
#include <initializer_list>

namespace
{
    /*
     * One AllocateLowPages() region holds the whole gate, offsets from Base:
     *   0x0000    code       : Enter, E32, X64Exit, Common32, Common64, Ret32
     *   0x1000    state      : [0] native rsp saved by Enter, [8] guest rsp to resume from
     *   0x2000    descriptors, 8 bytes each: native function pointer
     *   0xA000    stubs      , 16 bytes each, one per thunk
     *   0x17F000  initial guest stack top, grows down
     * The region must lie below 2 GiB so that every address fits in the 32-bit guest.
     */
    const uint32_t GateSize = 0x180000;
    const uint32_t StateOffset = 0x1000;
    const uint32_t DescriptorOffset = 0x2000;
    const uint32_t StubOffset = 0xA000;
    const uint32_t StackTopOffset = 0x17F000;
    const uint32_t MaxThunks = 2048;
    const uint32_t StubSize = 16;
    const uint32_t DescriptorSize = 8;

    class CCodeWriter
    {
    public:
        CCodeWriter(uint8_t * Start) : m_Start(Start), m_Pos(Start) {}
        uint32_t Address() const { return (uint32_t)(uintptr_t)m_Pos; }
        uint32_t Offset() const { return (uint32_t)(m_Pos - m_Start); }
        void Byte(uint8_t Value) { *m_Pos++ = Value; }
        void Bytes(std::initializer_list<uint8_t> Values) { for (uint8_t Value : Values) { Byte(Value); } }
        void Dword(uint32_t Value) { memcpy(m_Pos, &Value, sizeof(Value)); m_Pos += sizeof(Value); }
        void Word(uint16_t Value) { memcpy(m_Pos, &Value, sizeof(Value)); m_Pos += sizeof(Value); }
        void Align(uint32_t Alignment) { while ((uintptr_t)m_Pos % Alignment != 0) { Byte(0xCC); } }
    private:
        uint8_t * m_Start;
        uint8_t * m_Pos;
    };

    struct GateState
    {
        uint8_t * Base = nullptr;
        void (*Enter)(uint32_t) = nullptr;
        uint32_t Common32 = 0;
        uint32_t NextThunk = 0;
        std::unordered_map<uint64_t, uint32_t> Thunks;
    };

    static GateState g_state;

    uint32_t StateAddress(const GateState & state) { return (uint32_t)(uintptr_t)(state.Base + StateOffset); }

    bool BuildGate(GateState & state)
    {
        if (!state.Base)
        {
            state.Base = (uint8_t *)AllocateLowPages(GateSize, true);
        }
        memset(state.Base, 0xCC, 0x1000);
        const uint32_t S = StateAddress(state);
        const uint32_t Descriptors = (uint32_t)(uintptr_t)(state.Base + DescriptorOffset);

        *(uint64_t *)(state.Base + StateOffset + 0) = 0;
        *(uint64_t *)(state.Base + StateOffset + 8) = (uint64_t)(uintptr_t)(state.Base + StackTopOffset);

        CCodeWriter Code(state.Base);
        const uint32_t EnterAddress = Code.Address();
        const uint32_t E32 = EnterAddress + 0x40;
        const uint32_t X64Exit = E32 + 0x20;
        const uint32_t Common32 = X64Exit + 0x30;
        const uint32_t Common64 = Common32 + 0x20;
        const uint32_t Ret32 = Common64 + 0x60;

        /*
         * Enter(uint32_t Block), called from native code with Block in rdi (or edi I guess).
         * Saves the native callee-saved registers and the previous state[0] and
         * state[8], because a nested Execute reuses the same state slots. X64Exit
         * undoes this. Then it switches to the guest stack and far returns to E32
         * in 32-bit mode. Written itself in 64-bit mode.
         */
        /* push rbx; push rbp; push r12; push r13; push r14; push r15 */
        Code.Bytes({ 0x53, 0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57 });
        /* mov r11d, S */
        Code.Bytes({ 0x41, 0xBB }); Code.Dword(S);
        /* push qword [r11]          ; previous state[0] */
        Code.Bytes({ 0x41, 0xFF, 0x33 });
        /* push qword [r11+8]        ; previous state[8] */
        Code.Bytes({ 0x41, 0xFF, 0x73, 0x08 });
        /* mov [r11], rsp            ; state[0] = native rsp */
        Code.Bytes({ 0x49, 0x89, 0x23 });
        /* mov rax, [r11+8]          ; guest stack to resume from */
        Code.Bytes({ 0x49, 0x8B, 0x43, 0x08 });
        /* and rax, -16              ; align down */
        Code.Bytes({ 0x48, 0x83, 0xE0, 0xF0 });
        /* sub rax, 16               ; leave 16 bytes of slack */
        Code.Bytes({ 0x48, 0x83, 0xE8, 0x10 });
        /* mov rsp, rax */
        Code.Bytes({ 0x48, 0x89, 0xC4 });
        /* push rdi                  ; Block; the high dword is ignored by E32 */
        Code.Bytes({ 0x57 });
        /* push 0x23                 ; 32-bit code segment selector */
        Code.Bytes({ 0x6A, 0x23 });
        /* push E32 */
        Code.Bytes({ 0x68 }); Code.Dword(E32);
        /* retfq                     ; pops E32 into rip, 0x23 into cs */
        Code.Bytes({ 0x48, 0xCB });
        if (Code.Address() > E32) { return false; }

        /*
         * E32: 32-bit compatibility mode, reached by the retfq in Enter. The stack
         * holds the Block address as a 64-bit push. E32 loads the 0x2B data segment
         * selector into DS and ES, calls Block, then far jumps to X64Exit with
         * selector 0x33. Clobbers eax and ecx.
         */
        CCodeWriter Code32(state.Base + (E32 - EnterAddress));
        /* mov ax, 0x2B */
        Code32.Bytes({ 0x66, 0xB8, 0x2B, 0x00 });
        /* mov ds, ax */
        Code32.Bytes({ 0x8E, 0xD8 });
        /* mov es, ax */
        Code32.Bytes({ 0x8E, 0xC0 });
        /* pop eax                   ; low dword of Block */
        Code32.Bytes({ 0x58 });
        /* pop ecx                   ; high dword of the 64-bit push, discarded */
        Code32.Bytes({ 0x59 });
        /* call eax */
        Code32.Bytes({ 0xFF, 0xD0 });
        /* jmp far 0x33:X64Exit */
        Code32.Byte(0xEA); Code32.Dword(X64Exit); Code32.Word(0x33);
        if (Code32.Address() > X64Exit) { return false; }

        /*
         * X64Exit: 64-bit mode, reached by the far jump at the end of E32. Switches
         * back to the native stack and pops what Enter pushed, in reverse order:
         * state[8], state[0], then r15 through r12, rbp and rbx. Returns to the
         * native caller of Execute.
         */
        CCodeWriter CodeExit(state.Base + (X64Exit - EnterAddress));
        /* mov r11d, S */
        CodeExit.Bytes({ 0x41, 0xBB }); CodeExit.Dword(S);
        /* mov rsp, [r11]            ; native rsp */
        CodeExit.Bytes({ 0x49, 0x8B, 0x23 });
        /* pop qword [r11+8]         ; restore state[8] */
        CodeExit.Bytes({ 0x41, 0x8F, 0x43, 0x08 });
        /* pop qword [r11]           ; restore state[0] */
        CodeExit.Bytes({ 0x41, 0x8F, 0x03 });
        /* pop r15; pop r14; pop r13; pop r12; pop rbp; pop rbx */
        CodeExit.Bytes({ 0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5D, 0x5B });
        /* ret */
        CodeExit.Byte(0xC3);
        if (CodeExit.Address() > Common32) { return false; }

        /*
         * Common32: 32-bit guest-side entry for every thunk. A stub jumps here with
         * the thunk index in eax. Records the guest esp in state[8], so that a nested
         * Execute runs below this guest frame. Far jumps to Common64 with selector 0x33.
         * The guest esi and edi are not saved: the recompiler wraps calls that keep
         * live registers in Pushad/Popad and does not rely on callees preserving them.
         */
        CCodeWriter CodeCommon32(state.Base + (Common32 - EnterAddress));
        /* mov [S+8], esp */
        CodeCommon32.Bytes({ 0x89, 0x25 }); CodeCommon32.Dword(S + 8);
        /* jmp far 0x33:Common64 */
        CodeCommon32.Byte(0xEA); CodeCommon32.Dword(Common64); CodeCommon32.Word(0x33);
        if (CodeCommon32.Address() > Common64) { return false; }

        /*
         * Common64: 64-bit mode, reached from Common32 by a far jump. Calls the native
         * function registered for the thunk index in eax.  The guest esi and edi
         * are clobbered by the call, like in any 64-bit callee. All other registers are passthru
         *
         * r12 keeps the guest esp across the call. The native rsp comes from state[0]
         * and is aligned to 16 bytes for the call. The result is in rax, and the guest
         * reads only eax.
         *
         * The argument registers rdi, rsi and rdx are zero-extended before the call:
         * the upper halves of GPRs are architecturally undefined - we expect 64bit addresses.
         */
        CCodeWriter CodeCommon64(state.Base + (Common64 - EnterAddress));
        /* mov r11d, S */
        CodeCommon64.Bytes({ 0x41, 0xBB }); CodeCommon64.Dword(S);
        /* mov r12d, esp             ; guest esp, zero-extended */
        CodeCommon64.Bytes({ 0x41, 0x89, 0xE4 });
        /* mov esp, esp              ; zero the upper half of rsp */
        CodeCommon64.Bytes({ 0x89, 0xE4 });
        /* mov r10d, eax             ; thunk index */
        CodeCommon64.Bytes({ 0x41, 0x89, 0xC2 });
        /* shl r10d, 3               ; index * 8 */
        CodeCommon64.Bytes({ 0x41, 0xC1, 0xE2, 0x03 });
        /* add r10d, Descriptors */
        CodeCommon64.Bytes({ 0x41, 0x81, 0xC2 }); CodeCommon64.Dword(Descriptors);
        /* mov rax, [r10]            ; native function pointer */
        CodeCommon64.Bytes({ 0x49, 0x8B, 0x02 });
        /* mov rsp, [r11]            ; native rsp from state[0] */
        CodeCommon64.Bytes({ 0x49, 0x8B, 0x23 });
        /* and rsp, -16 */
        CodeCommon64.Bytes({ 0x48, 0x83, 0xE4, 0xF0 });
        /* mov edi, edi; mov esi, esi; mov edx, edx */
        CodeCommon64.Bytes({ 0x89, 0xFF, 0x89, 0xF6, 0x89, 0xD2 });
        /* call rax */
        CodeCommon64.Bytes({ 0xFF, 0xD0 });
        /* mov esp, r12d             ; back to the guest esp */
        CodeCommon64.Bytes({ 0x44, 0x89, 0xE4 });
        /* push 0x23 */
        CodeCommon64.Bytes({ 0x6A, 0x23 });
        /* push Ret32 */
        CodeCommon64.Byte(0x68); CodeCommon64.Dword(Ret32);
        /* retfq                     ; pops Ret32 into rip, 0x23 into cs */
        CodeCommon64.Bytes({ 0x48, 0xCB });
        if (CodeCommon64.Address() > Ret32) { return false; }

        /*
         * Ret32: 32-bit mode, back to the guest after the native call. Loads the 0x2B
         * data segment selector into DS and ES and returns. The return value is in eax.
         * The ret does not pop arguments, so the guest caller removes them. Clobbers edx.
         */
        CCodeWriter CodeRet32(state.Base + (Ret32 - EnterAddress));
        /* mov dx, 0x2B */
        CodeRet32.Bytes({ 0x66, 0xBA, 0x2B, 0x00 });
        /* mov ds, dx */
        CodeRet32.Bytes({ 0x8E, 0xDA });
        /* mov es, dx */
        CodeRet32.Bytes({ 0x8E, 0xC2 });
        /* ret */
        CodeRet32.Byte(0xC3);
        if (CodeRet32.Address() > StateAddress(state) - 0x10) { return false; }

        state.Enter = (void (*)(uint32_t))(uintptr_t)EnterAddress;
        state.Common32 = Common32;
        return true;
    }
}

namespace HeavensGate
{
    void Initialize()
    {
        BuildGate(g_state);
        g_state.Thunks.clear();
    }

    bool IsThunk(const void * Address)
    {
        GateState & state = g_state;
        return (const uint8_t *)Address >= state.Base && (const uint8_t *)Address < state.Base + GateSize;
    }

    void * HostThunk(void * Function)
    {
        GateState & state = g_state;
        if (IsThunk(Function))
        {
            return Function;
        }
        uint64_t Key = (uint64_t)(uintptr_t)Function;
        auto itr = state.Thunks.find(Key);
        if (itr != state.Thunks.end())
        {
            return (void *)(uintptr_t)itr->second;
        }
        if (state.NextThunk >= MaxThunks)
        {
            abort();
        }
        uint32_t Index = state.NextThunk++;
        uint8_t * Descriptor = state.Base + DescriptorOffset + Index * DescriptorSize;
        *(uint64_t *)Descriptor = (uint64_t)(uintptr_t)Function;

        uint8_t * StubPos = state.Base + StubOffset + Index * StubSize;
        /*
         * Stub: mov eax, Index; jmp Common32. The jmp's rel32 is relative to the end
         * of the 5-byte jmp. Address() at that point is the operand's position, so
         * the end is Address() + 4.
         */
        CCodeWriter Stub(StubPos);
        Stub.Byte(0xB8); Stub.Dword(Index);
        Stub.Byte(0xE9); Stub.Dword(state.Common32 - (Stub.Address() + 4));
        uint32_t StubAddress = (uint32_t)(uintptr_t)StubPos;
        state.Thunks[Key] = StubAddress;
        return (void *)(uintptr_t)StubAddress;
    }

    void Execute(void (*Block)())
    {
        g_state.Enter((uint32_t)(uintptr_t)Block);
    }
}

#endif
