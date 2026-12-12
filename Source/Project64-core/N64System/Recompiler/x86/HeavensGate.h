#pragma once
#include <stdint.h>

#if defined(DOWS)

namespace HeavensGate
{
    void Initialize();
    uint32_t HostHandle(const void * Object);
    void * HostThunk(void * Function, uint32_t ObjectArguments);
    void Execute(void (*Block)());
}

#else

namespace HeavensGate
{
    inline void Initialize() { }
    inline uint32_t HostHandle(const void * Object) { return (uint32_t)(uintptr_t)Object; }
    inline void * HostThunk(void * Function, uint32_t) { return Function; }
    inline void Execute(void (*Block)()) { Block(); }
}

#endif
