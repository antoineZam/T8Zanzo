// Checks what the STATS TIME line counts (src/perf.*): runs, mean and longest of a piece of work in microseconds, a
// fighter's frame intervals with those under half a frame and over one and a half, each cleared when taken. No Windows:
// runs on Linux too.
#include <string>

#include "../src/perf.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

constexpr uint64_t kPerSecond = 10'000'000;  // QueryPerformanceCounter's ticks on most PCs: 100 ns each

int Run() {
    perf::Stat s;
    Check(perf::Describe("reading", s.Take(), kPerSecond) == "reading 0", "no run: \"reading 0\"");
    s.Add(20);   // 2 us
    s.Add(100);  // 10 us
    s.Add(30);   // 3 us
    const perf::Stat::Taken t = s.Take();
    Check(t.count == 3 && t.total == 150 && t.longest == 100, "three runs: their count, total and longest");
    const std::string said = perf::Describe("reading", t, kPerSecond);
    Check(said == "reading 3 x 5.0 us (max 10.0)", "in microseconds: " + said);
    const perf::Stat::Taken again = s.Take();
    Check(again.count == 0 && again.total == 0 && again.longest == 0, "taken: from 0 again");

    perf::Intervals f;
    constexpr uint64_t kFrame = kPerSecond / 60;  // 166,666 ticks
    for (int i = 0; i < 8; ++i) f.Add(kFrame, kFrame);
    f.Add(kFrame / 3, kFrame);      // in the same render frame as the one before
    f.Add(2 * kFrame, kFrame);      // shown twice
    f.Add(kFrame * 3 / 2, kFrame);  // one and a half: neither
    const perf::Intervals::Taken g = f.Take();
    Check(g.gaps.count == 11 && g.shorter == 1 && g.longer == 1,
          "11 intervals, one under half a frame, one over one and a half (exactly 1.5 is neither)");
    const std::string frames = perf::Describe("P1 frames", g, kPerSecond);
    Check(frames == "P1 frames 11 x 17.9 ms (max 33.3), 1 under half a frame, 1 over one and a half",
          "in milliseconds: " + frames);
    const perf::Intervals::Taken none = f.Take();
    Check(none.gaps.count == 0 && none.shorter == 0 && none.longer == 0 &&
              perf::Describe("P2 frames", none, kPerSecond) ==
                  "P2 frames 0 x 0.0 ms (max 0.0), 0 under half a frame, 0 over one and a half",
          "taken: from 0 again");
    return testing::Verdict();
}

}  // namespace

#ifdef _WIN32
int wmain() { return Run(); }
#else
int main() { return Run(); }
#endif
