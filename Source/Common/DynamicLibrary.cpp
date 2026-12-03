#include "DynamicLibrary.h"
#if defined(_WIN32) || defined(DOWS)
#include <windows.h>
#else
#include <unistd.h>
#include <dlfcn.h>
#include <errno.h>
#endif

DynLibHandle DynamicLibraryOpen(const char *pccLibraryPath, bool ShowErrors)
{
    if (pccLibraryPath == nullptr)
    {
        return nullptr;
    }
#if defined(_WIN32) || defined(DOWS)
    UINT LastErrorMode = SetErrorMode(ShowErrors ? 0 : SEM_FAILCRITICALERRORS);
    DynLibHandle Lib = (DynLibHandle)LoadLibraryA(pccLibraryPath);
    SetErrorMode(LastErrorMode);
#else
    pjutil::DynLibHandle Lib = (pjutil::DynLibHandle)dlopen(pccLibraryPath, RTLD_NOW);
#endif
    return Lib;
}

void DynamicLibraryClose(DynLibHandle Lib)
{
    if (Lib != nullptr)
    {
#if defined(_WIN32) || defined(DOWS)
        FreeLibrary((HMODULE)Lib);
#else
        dlclose(Lib);
#endif
    }
}

void * DynamicLibraryGetProc(DynLibHandle Lib, const char * ProcedureName)
{
    if (ProcedureName == nullptr)
    {
        return nullptr;
    }

#if defined(_WIN32) || defined(DOWS)
    return (void*) GetProcAddress((HMODULE)Lib, ProcedureName);
#else
    return dlsym(Lib, ProcedureName);
#endif
}

