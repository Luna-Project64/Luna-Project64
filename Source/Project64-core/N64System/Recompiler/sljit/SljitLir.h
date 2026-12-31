#pragma once

/*
 * The Windows headers used on Linux and macOS define _WIN64. SLJIT would pick the
 * Windows calling convention here, but not in its own C file.
 */
#if defined(__linux__) || defined(__APPLE__)
#pragma push_macro("_WIN32")
#pragma push_macro("_WIN64")
#undef _WIN32
#undef _WIN64
#endif

#include <3rdParty/sljit/sljit_src/sljitLir.h>

#if defined(__linux__) || defined(__APPLE__)
#pragma pop_macro("_WIN64")
#pragma pop_macro("_WIN32")
#endif
