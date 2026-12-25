#pragma once

// CRT/Win32 spellings the shared core sources use, for the Linux node; Windows gets nothing from here.
//
// ⚠ localtime_s(&tm, &t) and localtime_r(&t, &tm) take the same two arguments in the OPPOSITE order.
// The translation lives here once, never at a call site.

#ifndef _WIN32

#include <ctime>
#include <cstring>

// Windows argument order, POSIX implementation. 0 on success, like the CRT one.
inline int localtime_s(std::tm* tmDest, const std::time_t* src) {
    if (tmDest == nullptr || src == nullptr) return -1;
    return ::localtime_r(src, tmDest) == nullptr ? -1 : 0;
}

// A wipe the optimiser may not delete: explicit_bzero guarantees it, the volatile loop is the fallback.
inline void SecureZeroMemory(void* p, std::size_t n) {
    if (p == nullptr || n == 0) return;
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 25))
    ::explicit_bzero(p, n);
#else
    auto* volatile q = static_cast<volatile unsigned char*>(p);
    while (n--) *q++ = 0;
#endif
}

#endif  // !_WIN32
