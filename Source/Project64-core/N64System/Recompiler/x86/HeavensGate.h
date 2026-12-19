#pragma once
#include <stdint.h>

#if defined(DOWS)

namespace HeavensGate
{
    void Initialize();
    void * HostThunk(void * Function);
    void Execute(void (*Block)());
}

#else

namespace HeavensGate
{
    inline void Initialize() { }
    inline void * HostThunk(void * Function) { return Function; }
    inline void Execute(void (*Block)()) { Block(); }
}

#endif
