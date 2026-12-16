#include "perf.h"

#include <cstdio>

namespace zanzo::perf {

namespace {

double In(uint64_t ticks, uint64_t ticksPerSecond, double unitsPerSecond) {
    return ticksPerSecond ? static_cast<double>(ticks) * unitsPerSecond / static_cast<double>(ticksPerSecond) : 0;
}

}  // namespace

Stat::Taken Stat::Take() {
    return {.count = count_.exchange(0, std::memory_order_relaxed),
            .total = total_.exchange(0, std::memory_order_relaxed),
            .longest = longest_.exchange(0, std::memory_order_relaxed)};
}

Intervals::Taken Intervals::Take() {
    return {.gaps = gaps_.Take(),
            .shorter = shorter_.exchange(0, std::memory_order_relaxed),
            .longer = longer_.exchange(0, std::memory_order_relaxed)};
}

std::string Describe(const char* name, const Stat::Taken& t, uint64_t ticksPerSecond) {
    char b[128];
    if (t.count)
        snprintf(b, sizeof b, "%s %llu x %.1f us (max %.1f)", name, static_cast<unsigned long long>(t.count),
                 In(t.total, ticksPerSecond, 1e6) / static_cast<double>(t.count), In(t.longest, ticksPerSecond, 1e6));
    else
        snprintf(b, sizeof b, "%s 0", name);
    return b;
}

std::string Describe(const char* name, const Intervals::Taken& t, uint64_t ticksPerSecond) {
    const Stat::Taken& g = t.gaps;
    char b[160];
    snprintf(b, sizeof b, "%s %llu x %.1f ms (max %.1f), %llu under half a frame, %llu over one and a half", name,
             static_cast<unsigned long long>(g.count),
             g.count ? In(g.total, ticksPerSecond, 1e3) / static_cast<double>(g.count) : 0.0,
             In(g.longest, ticksPerSecond, 1e3), static_cast<unsigned long long>(t.shorter),
             static_cast<unsigned long long>(t.longer));
    return b;
}

}  // namespace zanzo::perf
