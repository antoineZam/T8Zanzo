#pragma once
#include <atomic>
#include <cstdint>
#include <string>

// What the mod costs the game, for the STATS TIME line at the end of a match: how many times a piece of work ran on the
// game thread, its mean and its longest, in the ticks of a clock (QueryPerformanceCounter's, in main.cpp), and how
// regularly a fighter's frames come. Written by the game thread only, read and cleared by the watch thread when the
// match is left (relaxed atomics, each counter taken on its own: a pass running then may count in this match and in
// the next, its microseconds on one side, its run on the other; nothing is lost). Pure logic, no Windows: its tests
// run on Linux too.
namespace zanzo::perf {

// How long a piece of work took, over its runs.
class Stat {
   public:
    struct Taken {
        uint64_t count = 0, total = 0, longest = 0;  // ticks
    };
    void Add(uint64_t ticks) {
        count_.fetch_add(1, std::memory_order_relaxed);
        total_.fetch_add(ticks, std::memory_order_relaxed);
        if (ticks > longest_.load(std::memory_order_relaxed)) longest_.store(ticks, std::memory_order_relaxed);
    }
    Taken Take();  // what was added since the last Take, and from 0 again

   private:
    std::atomic<uint64_t> count_{0}, total_{0}, longest_{0};
};

// The time between a fighter's frames: at 60 frames a second, 16.7 ms each. One under half a frame came in the same
// render frame as the one before (the screen showed only the second); one over one and a half frames was shown twice.
class Intervals {
   public:
    struct Taken {
        Stat::Taken gaps;
        uint64_t shorter = 0, longer = 0;  // under half a frame, over one and a half
    };
    // The next frame came `ticks` after the one before; `frame` is a frame's length in ticks.
    void Add(uint64_t ticks, uint64_t frame) {
        gaps_.Add(ticks);
        if (2 * ticks < frame) shorter_.fetch_add(1, std::memory_order_relaxed);
        if (2 * ticks > 3 * frame) longer_.fetch_add(1, std::memory_order_relaxed);
    }
    Taken Take();

   private:
    Stat gaps_;
    std::atomic<uint64_t> shorter_{0}, longer_{0};
};

// "reading 7126 x 3.1 us (max 40.2)": a Stat's runs, mean and longest in microseconds ("reading 0" without a run).
std::string Describe(const char* name, const Stat::Taken& t, uint64_t ticksPerSecond);
// "P1 frames 7125 x 16.7 ms (max 34.1), 2 under half a frame, 1 over one and a half".
std::string Describe(const char* name, const Intervals::Taken& t, uint64_t ticksPerSecond);

}  // namespace zanzo::perf
