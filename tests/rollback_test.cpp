// The tracker on a frame counter that goes back (rollback: the game plays some frames again) and on a new round:
// the inputs before the frames played again are kept (a sidestep tap is not lost), the frames played again count
// once, with the inputs of their new play; a new round starts a new history.
#include <cstdio>
#include <cstring>

#include "../src/game.h"
#include "../src/track.h"

using namespace zanzo;

namespace {

constexpr uint32_t N = 0, UP = track::UP, DOWN = track::DOWN, kNeutralMove = 32769;

// A fake player struct, at the offsets the tracker reads.
struct FakePlayer {
    alignas(16) uint8_t mem[0x3000] = {};
    void Set(uint32_t frame, uint32_t move, uint32_t input) {
        const game::Offsets o;
        memcpy(mem + o.frame, &frame, 4);
        memcpy(mem + o.move, &move, 4);
        memcpy(mem + o.input, &input, 4);
    }
};

int g_fails = 0;
void Check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_fails += !ok;
}

}  // namespace

int wmain() {
    FakePlayer p1, p2;
    const uintptr_t players[2] = {reinterpret_cast<uintptr_t>(p1.mem), reinterpret_cast<uintptr_t>(p2.mem)};
    const game::Offsets o;
    track::Tracker t("TEST");
    t.SetLogMoves(false);
    const track::History& h = t.Inputs(0);
    auto step = [&](uint32_t frame, uint32_t input) {
        p1.Set(frame, kNeutralMove, input);
        p2.Set(frame, kNeutralMove, N);
        t.Sample(players, o);
    };
    // frames 100..109 neutral, a sidestep tap (up) on 110, neutral 111..113
    for (uint32_t f = 100; f <= 113; ++f) step(f, f == 110 ? UP : N);
    Check(h.n == 14 && h.w[3] == UP, "14 inputs, the tap 3 frames back");

    // Rollback of 3 frames (the game plays 111..113 again): the tap before them is kept, the frames count once.
    for (uint32_t f = 111; f <= 113; ++f) step(f, N);
    Check(h.n == 14 && h.w[3] == UP, "3-frame rollback: still 14 inputs, the tap kept");

    // A rollback that lands in the middle with other inputs: the new play's inputs replace the old ones.
    step(112, DOWN);
    step(113, N);
    step(114, N);
    Check(h.n == 15 && h.w[2] == DOWN && h.w[4] == UP, "frames played again with other inputs: those inputs count");

    // A new round: the frame counter far back clears the history.
    for (uint32_t f = 5; f <= 8; ++f) step(f, N);
    Check(h.n == 4, "new round (frame 114 -> 5): history starts again");

    // The counter starting again at 1 a few frames later (seen in Practice): a new round, not a rollback.
    for (uint32_t f = 9; f <= 20; ++f) step(f, N);
    for (uint32_t f = 1; f <= 3; ++f) step(f, N);
    Check(h.n == 3, "frame 20 -> 1: a new round (history 1..3), not a 20-frame rollback");

    track::History d;
    for (uint32_t w = 1; w <= 10; ++w) d.Push(w);  // newest first: 10 9 8 ... 1
    d.DropNewest(3);
    Check(d.n == 7 && d.w[0] == 7 && d.w[6] == 1, "DropNewest(3) forgets the 3 newest");
    d.DropNewest(20);
    Check(d.n == 0, "DropNewest beyond the size empties it");
    printf("%s\n", g_fails ? "FAILED" : "all ok");
    return g_fails ? 1 : 0;
}
