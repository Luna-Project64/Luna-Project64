#include "MemoryManagement.h"
#include <stdint.h>
#include <stdlib.h>
#if defined(_WIN32) || defined(DOWS)
#include <windows.h>
#else
#include <errno.h>
#include <sys/mman.h>
#endif

#ifdef DOWS
extern "C"
{
LONG WINAPI NtAllocateVirtualMemory( HANDLE process, PVOID *ret, ULONG_PTR zero_bits, SIZE_T *size_ptr, ULONG type, ULONG protect );
}
#endif

static bool TranslateFromMemProtect(MEM_PROTECTION memProtection, int & OsMemProtection)
{
#if defined(_WIN32) || defined(DOWS)
    switch (memProtection)
    {
    case MEM_NOACCESS: OsMemProtection = PAGE_NOACCESS; break;
    case MEM_READONLY: OsMemProtection = PAGE_READONLY; break;
    case MEM_READWRITE: OsMemProtection = PAGE_READWRITE; break;
    case MEM_EXECUTE_READWRITE: OsMemProtection = PAGE_EXECUTE_READWRITE; break;
    default:
        return false;
    }
#else
    switch (memProtection)
    {
    case MEM_NOACCESS: OsMemProtection = PROT_NONE; break;
    case MEM_READONLY: OsMemProtection = PROT_READ; break;
    case MEM_READWRITE: OsMemProtection = PROT_READ | PROT_WRITE; break;
    case MEM_EXECUTE_READWRITE: OsMemProtection = PROT_READ | PROT_WRITE | PROT_EXEC; break;
    default:
        return false;
    }
#endif
    return true;
}

#if defined(_WIN32) || defined(DOWS)
static bool TranslateToMemProtect(int OsMemProtection, MEM_PROTECTION & memProtection)
{
    switch (OsMemProtection)
    {
    case PAGE_NOACCESS: memProtection = MEM_NOACCESS; break;
    case PAGE_READONLY: memProtection = MEM_READONLY; break;
    case PAGE_READWRITE: memProtection = MEM_READWRITE; break;
    case PAGE_EXECUTE_READWRITE: memProtection = MEM_EXECUTE_READWRITE; break;
    default:
        return false;
    }
    return true;
}
#endif

void* AllocateAddressSpace(size_t size, void* base_address)
{
#if defined(_WIN32) || defined(LUNA_SLJIT)
    return VirtualAlloc(base_address, size, MEM_RESERVE | MEM_TOP_DOWN, PAGE_NOACCESS);
#elif defined(DOWS)
    if (base_address)
    {
        return VirtualAlloc(base_address, size, MEM_RESERVE | MEM_TOP_DOWN, PAGE_NOACCESS);
    }
    else
    {
        void* ret = NULL;
        LONG st = NtAllocateVirtualMemory( GetCurrentProcess(), &ret, 0x7fffffff, &size, MEM_RESERVE | MEM_TOP_DOWN, PAGE_NOACCESS);
        if (st)
            abort();

        return ret;
    }
#else
    void * ptr = mmap(nullptr, size, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_32BIT, -1, 0);
    if (ptr == MAP_FAILED)
    {
        abort();
    }
    msync(ptr, size, MS_SYNC | MS_INVALIDATE);
    return ptr;
#endif
}

bool FreeAddressSpace(void* addr, size_t size)
{
#if defined(_WIN32) || defined(DOWS)
    size = 0; // Unused
    return VirtualFree(addr, 0, MEM_RELEASE) != 0;
#else
    msync(addr, size, MS_SYNC);
    munmap(addr, size);
    return true;
#endif
}

void* CommitMemory(void* addr, size_t size, MEM_PROTECTION memProtection)
{
    int OsMemProtection;
    if (!TranslateFromMemProtect(memProtection, OsMemProtection))
    {
        return nullptr;
    }
#if defined(_WIN32) || defined(DOWS)
    return VirtualAlloc(addr, size, MEM_COMMIT, OsMemProtection);
#else
    void * ptr = mmap(addr, size, OsMemProtection, MAP_FIXED | MAP_SHARED | MAP_ANON, -1, 0);
    if (ptr == MAP_FAILED)
    {
        return nullptr;
    }
    msync(addr, size, MS_SYNC | MS_INVALIDATE);
    return ptr;
#endif
}

bool DecommitMemory(void* addr, size_t size)
{
#if defined(_WIN32) || defined(DOWS)
    return VirtualFree((void*)addr, size, MEM_DECOMMIT) != 0;
#else
    // Instead of unmapping the address, we're just gonna trick
    // the TLB to mark this as a new mapped area which, due to
    // demand paging, will not be committed until used.

    mmap(addr, size, PROT_NONE, MAP_FIXED | MAP_PRIVATE | MAP_ANON, -1, 0);
    msync(addr, size, MS_SYNC | MS_INVALIDATE);

    return true;
#endif
}

bool ProtectMemory(void* addr, size_t size, MEM_PROTECTION memProtection, MEM_PROTECTION * OldProtect)
{
    int OsMemProtection;
    if (!TranslateFromMemProtect(memProtection, OsMemProtection))
    {
        return false;
    }

#if defined(_WIN32) || defined(DOWS)
    DWORD OldOsProtect;
    BOOL res = VirtualProtect(addr, size, OsMemProtection, &OldOsProtect);
    if (OldProtect != nullptr)
    {
        if (!TranslateToMemProtect(OldOsProtect, *OldProtect))
        {
            return false;
        }
    }
    return res != 0;
#else
    return mprotect(addr, size, OsMemProtection) == 0;
#endif
}

void* AllocateLowPermanent(size_t size, size_t alignment)
{
    static uint8_t* Current = nullptr;
    static size_t Remaining = 0;
    const size_t ChunkSize = 0x10000; // pretty sure that is a crazy overkill

    if (alignment == 0)
    {
        alignment = 1;
    }

    if (!Current)
    {
        uint8_t* block = (uint8_t*)AllocateAddressSpace(ChunkSize);
        if (block == nullptr || CommitMemory(block, ChunkSize, MEM_READWRITE) == nullptr)
        {
            abort();
        }
        Current = block;
        Remaining = ChunkSize;
    }

    uintptr_t aligned = ((uintptr_t)Current + alignment - 1) & ~((uintptr_t)alignment - 1);
    if ((aligned - (uintptr_t)Current) + size > Remaining)
        abort();

    size_t used = (size_t)(aligned - (uintptr_t)Current) + size;
    Current += used;
    Remaining -= used;
    return (void*)aligned;
}
