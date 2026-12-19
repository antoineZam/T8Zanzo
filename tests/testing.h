#pragma once
// What the tests share: a check that prints "ok" or "FAIL" and counts the failures, the closing verdict (the exit
// code), fake player structs at the offsets the tracker reads, and a tracker reading two of them.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "../src/game.h"
#include "../src/track.h"

namespace zanzo::testing {

inline int g_fails = 0;

// The output unbuffered (set before main): a test that crashes still shows how far it went, in the CI's log and in
// the annotation build.bat writes for a failed test.
inline const bool g_unbuffered = setvbuf(stdout, nullptr, _IONBF, 0) == 0;

inline void Check(bool ok, const std::string& what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    g_fails += !ok;
}

// The last line ("all ok" or "FAILED") and the test program's exit code.
inline int Verdict() {
    printf("%s\n", g_fails ? "FAILED" : "all ok");
    return g_fails ? 1 : 0;
}

struct FakePlayer {
    uint8_t mem[0x3000] = {};  // no alignment needed: the tracker copies what it reads
    uintptr_t Address() const { return reinterpret_cast<uintptr_t>(mem); }
    void Set(uint32_t frame, uint32_t move, uint32_t input, uint32_t moveFrame = 0) {
        const game::Offsets o;
        memcpy(mem + o.frame, &frame, sizeof frame);
        memcpy(mem + o.move, &move, sizeof move);
        memcpy(mem + o.input, &input, sizeof input);
        memcpy(mem + o.moveFrame, &moveFrame, sizeof moveFrame);
    }
};

// Two fake players and a tracker reading them (move log off).
struct FakeMatch {
    FakePlayer p1, p2;
    track::Tracker tracker{"TEST"};
    FakeMatch() { tracker.SetLogMoves(false); }
    void Sample() {
        const uintptr_t players[2] = {p1.Address(), p2.Address()};
        tracker.Sample(players, game::Offsets{});
    }
};

}  // namespace zanzo::testing
