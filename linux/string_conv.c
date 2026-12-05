#include "string_conv.h"

#include <windows.h>
#include <stdlib.h>

char* path_WinA_to_Unix(const char* path)
{
    if (!path)
    {
        return NULL;
    }

    return rstr_dup(path);
}

char* path_WinW_to_Unix(const wchar_t* path)
{
    if (!path)
    {
        return NULL;
    }

    return path_WinW_to_WinA(path);
}

wchar_t* path_Unix_to_WinW(const char* path)
{
    if (!path)
    {
        return NULL;
    }

    int len = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    if (len == 0)
    {
        return NULL;
    }

    wchar_t* result = (wchar_t*)HeapAlloc(GetProcessHeap(), 0, len * sizeof(wchar_t));
    if (!result)
    {
        return NULL;
    }

    MultiByteToWideChar(CP_UTF8, 0, path, -1, result, len);
    return result;
}

char* path_Unix_to_WinA(const char* path)
{
    if (!path)
    {
        return NULL;
    }

    return rstr_dup(path);
}

char* path_WinW_to_WinA(const wchar_t* path)
{
    if (!path)
    {
        return NULL;
    }

    int len = WideCharToMultiByte(CP_UTF8, 0, path, -1, NULL, 0, NULL, NULL);
    if (len == 0)
    {
        return NULL;
    }

    char* result = (char*)HeapAlloc(GetProcessHeap(), 0, len * sizeof(char));
    if (!result)
    {
        return NULL;
    }

    WideCharToMultiByte(CP_UTF8, 0, path, -1, result, len, NULL, NULL);
    return result;
}

char* path_URI_to_Unix(const char* uri)
{
    if (strncmp(uri, "file://", 7) != 0)
    {
        return NULL;
    }

    size_t len = strlen(uri);
    char* path = (char*)HeapAlloc(GetProcessHeap(), 0, len * sizeof(char));
    if (!path)
    {
        return NULL;
    }

    size_t needed = 0;
    char* dst = path;
    for (const char* src = uri + 7; *src; src++)
    {
        char next;
        if (*src == '%' && isxdigit(*(src + 1)) && isxdigit(*(src + 2)))
        {
            char buf[3];
            memcpy(buf, src + 1, 2 * sizeof(char));
            buf[2] = 0;

            int ih = strtol(buf, NULL, 16);

            src += 2; /* Advance to end of escape */
            next = (char) ih;
        }
        else
        {
            next = *src;
        }

        *dst++ = next;
    }

    *dst = '\0';

    return path;
}

void str_free(void* path)
{
    if (!path)
    {
        return;
    }

    HeapFree(GetProcessHeap(), 0, (LPVOID)path);
}

char* rstr_dup(const char* str)
{
    if (!str)
    {
        return NULL;
    }

    size_t len = strlen(str) + 1;
    char* dup = (char*)HeapAlloc(GetProcessHeap(), 0, len * sizeof(char));
    memcpy(dup, str, len);
    return dup;
}

char* rstr_W2A(const wchar_t* str)
{
    if (!str)
    {
        return NULL;
    }

    int len = WideCharToMultiByte(CP_UTF8, 0, str, -1, NULL, 0, NULL, NULL);
    if (len == 0)
    {
        return NULL;
    }

    char* result = (char*)HeapAlloc(GetProcessHeap(), 0, len * sizeof(char));
    if (!result)
    {
        return NULL;
    }

    WideCharToMultiByte(CP_UTF8, 0, str, -1, result, len, NULL, NULL);
    return result;
}