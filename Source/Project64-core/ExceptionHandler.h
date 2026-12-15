#pragma once

#ifdef _WIN32
#include <excpt.h>

#define __except_try() __try
#define __except_catch() __except (g_MMU->MemoryFilter(_exception_code(), _exception_info()))
#define __except_endtry()
#elif DOWS
#include <wine/exception.h>

#define __except_try() __TRY
#define __except_catch() __EXCEPT (dows_filter)
#define __except_endtry() __ENDTRY

static inline int dows_filter(struct _EXCEPTION_POINTERS* ptr)
{
    return g_MMU->MemoryFilter(ptr->ExceptionRecord->ExceptionCode, ptr);
}
#else
#define __except_try() __try
#define __except_catch() __catch (...)
#define __except_endtry()
#endif
