#pragma once
#include <windows.h>

#include <cstdint>

// The clock the mod's time counts are in (STATS TIME, the copies' build): QueryPerformanceCounter's ticks, a user-mode
// read of the processor's counter on current Windows.
namespace zanzo::ticks {

inline uint64_t Now() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}

inline uint64_t PerSecond() {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return static_cast<uint64_t>(f.QuadPart);
}

// Ticks as microseconds.
inline double Us(uint64_t t) { return static_cast<double>(t) * 1e6 / static_cast<double>(PerSecond()); }

}  // namespace zanzo::ticks
