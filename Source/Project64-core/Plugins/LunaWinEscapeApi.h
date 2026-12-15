#pragma once
#include <stddef.h>
#include <stdint.h>

struct LunaWinEscapeFilter
{
    const char* name;       // e.g. "N64 ROMs"
    const char* extensions; // e.g. "*.z64;*.n64"
};

struct LunaWinEscapeApi
{
    uint32_t size; // sizeof(LunaWinEscapeApi)

    void (*OpenNativeFor)(const char* path);
    size_t (*OpenFileDialog)(void* hwndOwner
                          , int32_t fileMustExist
                          , const LunaWinEscapeFilter* filters
                          , int32_t filtersCount
                          , const char* initialDir
                          , char* out
                          , size_t outSize);

    size_t (*SaveFileDialog)(void* hwndOwner
                           , const LunaWinEscapeFilter* filters
                           , int32_t filtersCount
                           , const char* defaultName
                           , const char* initialDir
                           , char* out
                           , size_t outSize);

    size_t (*ChooseDirectory)(void* hwndOwner
                            , const wchar_t* title
                            , const char* initialDir
                            , char* out
                            , size_t outSize);
};
