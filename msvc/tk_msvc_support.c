/* MSVC-only support: POSIX functions the engine references that MSVC lacks. */
#ifdef _MSC_VER
#include <winsock2.h>   /* struct timeval */
#include <windows.h>

/* gettimeofday via the Win32 system clock (FILETIME is 100ns ticks since 1601). */
int gettimeofday(struct timeval *tv, void *tz)
{
    FILETIME ft;
    ULARGE_INTEGER u;
    (void)tz;
    if (!tv) return -1;
    GetSystemTimeAsFileTime(&ft);
    u.LowPart  = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    u.QuadPart -= 116444736000000000ULL;      /* 1601 -> 1970 epoch */
    tv->tv_sec  = (long)(u.QuadPart / 10000000ULL);
    tv->tv_usec = (long)((u.QuadPart % 10000000ULL) / 10);
    return 0;
}
#endif
