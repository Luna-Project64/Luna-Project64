#pragma once

#include <stddef.h>

enum MEM_PROTECTION
{
    MEM_NOACCESS,
    MEM_READONLY,
    MEM_READWRITE,
    MEM_EXECUTE_READWRITE,
};

// ProtectMemory() works on whole pages of the host. Smaller parts of a page stay writable until all of it is protected.
#if defined(__APPLE__)
constexpr size_t HostPageSize = 0x4000;
#else
constexpr size_t HostPageSize = 0x1000;
#endif

void* AllocateAddressSpace(size_t size, void * base_address = 0);
bool FreeAddressSpace(void* addr, size_t size);
void* CommitMemory(void* addr, size_t size, MEM_PROTECTION memProtection);
bool DecommitMemory(void* addr, size_t size);
bool ProtectMemory(void* addr, size_t size, MEM_PROTECTION memProtection, MEM_PROTECTION * OldProtect = nullptr);

void* AllocateLowPermanent(size_t size, size_t alignment);
