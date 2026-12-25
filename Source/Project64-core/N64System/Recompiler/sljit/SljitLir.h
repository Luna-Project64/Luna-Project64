#pragma once

/*
 * The Windows headers used on Linux define _WIN64. SLJIT would pick the
 * Windows calling convention here, but not in its own C file.
 */
#ifdef __linux__
#pragma push_macro("_WIN32")
#pragma push_macro("_WIN64")
#undef _WIN32
#undef _WIN64
#endif

#include <3rdParty/sljit/sljit_src/sljitLir.h>

#ifdef __linux__
#pragma pop_macro("_WIN64")
#pragma pop_macro("_WIN32")
#endif
