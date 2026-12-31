#include <windows.h>
#include <commctrl.h>
#include <dows.h>

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef __APPLE__
#include <limits.h>
#include <mach-o/dyld.h>
#endif
#include <sys/resource.h>

#include <string>

#ifdef __APPLE__
#define DLL_SUFFIX ".dylib"
#else
#define DLL_SUFFIX ".so"
#endif

typedef int (*WinMainFn)(HMODULE, int argc, char **argv);

static char *strmake( const char* fmt, ... ) __attribute__ ((__format__ (__printf__, 1, 2)));
static inline char *strmake( const char* fmt, ... )
{
    int n;
    size_t size = 100;
    va_list ap;

    for (;;)
    {
        char *p = (char*) malloc( size + 10 );
        va_start( ap, fmt );
	n = vsnprintf( p, size, fmt, ap );
	va_end( ap );
        if (n == -1) size *= 2;
        else if ((size_t)n >= size) size = n + 1;
        else return p;
        free( p );
    }
}

static inline char *get_dirname( const char *file )
{
    const char *end = strrchr( file, '/' );
    if (!end) return strdup( "." );
    if (end == file) end++;
    return strmake( "%.*s", (int)(end - file), file );
}

static inline char *get_bindir( const char *argv0 )
{
#ifndef _WIN32
    char *dir = NULL;

#if defined(__linux__) || defined(__FreeBSD_kernel__) || defined(__NetBSD__) \
        || defined(__CYGWIN__) || defined(__MSYS__)
    dir = realpath( "/proc/self/exe", NULL );
#elif defined (__FreeBSD__) || defined(__DragonFly__)
    static int pathname[] = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1 };
    size_t path_size = PATH_MAX;
    char *path = xmalloc( path_size );
    if (!sysctl( pathname, ARRAY_SIZE(pathname), path, &path_size, NULL, 0 ))
        dir = realpath( path, NULL );
    free( path );
#elif defined(__APPLE__)
    uint32_t path_size = PATH_MAX;
    char *path = (char *) malloc( path_size );
    if (!_NSGetExecutablePath( path, &path_size ))
        dir = realpath( path, NULL );
    free( path );
#endif
    if (!dir && !(dir = realpath( argv0, NULL ))) return NULL;
    return get_dirname( dir );
#else
    char path[MAX_PATH], *p;
    GetModuleFileNameA( NULL, path, ARRAYSIZE(path) );
    for (p = path; *p; p++) if (*p == '\\') *p = '/';
    return get_dirname( path );
#endif
}

static void set_fd_limit()
{
    constexpr rlim_t max_fds = 10 * 1024;
    struct rlimit limit;
    if (getrlimit(RLIMIT_NOFILE, &limit) != 0) {
        limit.rlim_max = max_fds;
    }

    limit.rlim_cur = limit.rlim_max < max_fds ? limit.rlim_max : max_fds;
    setrlimit(RLIMIT_NOFILE, &limit);
}

__attribute__((visibility("hidden"))) IMAGE_DOS_HEADER __ImageBase;

static int app_main(int argc, char** argv) {
    // Load this library deferred, things explode if you dont
    HMODULE comctl32 = LoadLibraryA("comctl32.dll");
    if (!comctl32) {
        fputs("failed to load comctl32.dll (list-view controls unavailable)\n", stderr);
        return 1;
    }

    auto initCommonControlsEx = reinterpret_cast<BOOL(WINAPI*)(const INITCOMMONCONTROLSEX*)>(GetProcAddress(comctl32, "InitCommonControlsEx"));
    if (!initCommonControlsEx) {
        fputs("InitCommonControlsEx not found in comctl32.dll\n", stderr);
        return 1;
    }

    INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_LISTVIEW_CLASSES };
    if (!initCommonControlsEx(&controls)) {
        fputs("InitCommonControlsEx failed\n", stderr);
        return 1;
    }

    // Preload a couple libraries - it is pretty much required to have them working
    LoadLibrary("opengl32.dll");
    // LoadLibrary("dinput.dll");
    // LoadLibrary("xinput.dll");

    std::string path = get_bindir(*argv);

    HMODULE luna = LoadLibraryA((path + "/libluna" DLL_SUFFIX).c_str());
    if (!luna)  {
        fputs("failed to load luna\n", stderr);
        return 1;
    }

    auto winMain = reinterpret_cast<WinMainFn>(GetProcAddress(luna, "xWinMain"));
    if (!winMain) {
        fputs("WinMain not found in luna\n", stderr);
        return 1;
    }

    winMain(luna, argc, (char**) argv);
    // There is like no chance to cleanly finish, so just bail out.
    _Exit(0);
}

int main(int argc, char** argv) {
    set_fd_limit();
    return dows_run_main((HMODULE) &__ImageBase, app_main, argc, argv);
}
