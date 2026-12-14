// The tracker on a frame counter that goes back (rollback: the game plays some frames again) and on a new round:
// a perfect EWGF whose frames are played again is still seen, once; a new round starts a new history.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../src/game.h"
#include "../src/track.h"

using namespace zanzo;

namespace {

constexpr uint32_t F = 0x8, N = 0x0, DF = 0xA, B2 = 0x8000;

// A fake player struct, at the offsets the tracker reads.
struct FakePlayer {
    alignas(16) uint8_t mem[0x3000] = {};
    void Set(uint32_t frame, uint32_t move, uint32_t input) {
        game::Offsets o;
        memcpy(mem + o.frame, &frame, 4);
        memcpy(mem + o.move, &move, 4);
        memcpy(mem + o.input, &input, 4);
    }
};

struct Seen {
    uint32_t frame, from, to;
    uint32_t perfect;
    int n;
};
std::vector<Seen> g_seen;

void OnMove(int side, uint32_t frame, uint32_t from, uint32_t to, const track::History& h) {
    if (side == 0) g_seen.push_back({frame, from, to, track::PerfectInput(h, B2), h.n});
}

int g_fails = 0;
void Check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_fails += !ok;
}

}  // namespace

int main() {
    FakePlayer p1, p2;
    uintptr_t players[2] = {reinterpret_cast<uintptr_t>(p1.mem), reinterpret_cast<uintptr_t>(p2.mem)};
    game::Offsets o;
    track::Tracker t("TEST", &OnMove);
    t.SetLogMoves(false);
    auto step = [&](uint32_t frame, uint32_t move, uint32_t input) {
        p1.Set(frame, move, input);
        p2.Set(frame, 32769, 0);
        t.Sample(players, o);
    };
    // frames 100..109 neutral, then f (110), n (111), df+2 (112, the 1-frame move 1834), 1845 (113, the electric)
    for (uint32_t f = 100; f < 110; ++f) step(f, 32769, N);
    step(110, 32769, F);
    step(111, 32769, N);
    step(112, 1834, DF | B2);
    step(113, 1845, DF | B2);
    Check(g_seen.size() == 2 && g_seen[1].to == 1845 && g_seen[1].perfect == B2, "perfect EWGF seen");

    // Rollback of 3 frames (the game plays 111..113 again): the history keeps 100..110, the EWGF is seen again,
    // still perfect (before the fix the history was cleared and the f was lost).
    g_seen.clear();
    step(111, 32769, N);
    step(112, 1834, DF | B2);
    step(113, 1845, DF | B2);
    Check(g_seen.size() == 2 && g_seen[1].frame == 113 && g_seen[1].perfect == B2 && g_seen[1].n == 14,
          "after a 3-frame rollback the history still has the f: perfect again, 14 inputs (100..113)");

    // A rollback that lands in the middle of the motion with other inputs: the old ones of those frames are gone.
    g_seen.clear();
    step(112, 32769, N);  // this time n instead of df+2 on frame 112
    step(113, 1834, DF | B2);
    step(114, 1845, DF | B2);
    Check(g_seen.size() == 2 && g_seen[1].perfect == 0, "frames played again with other inputs: those inputs count");

    // A new round: the frame counter far back clears the history.
    g_seen.clear();
    step(5, 32769, N);
    step(6, 32769, F);
    step(7, 1834, DF | B2);
    step(8, 1845, DF | B2);
    Check(g_seen.size() == 2 && g_seen[1].n == 4 && g_seen[1].perfect == 0,
          "new round (frame 114 -> 5): history starts again (f, n, df+2 then needs 3 frames: n missing -> not perfect)");

    // The counter starting again at 1 a few frames later (seen in Practice): a new round, not a rollback.
    for (uint32_t f = 9; f <= 20; ++f) step(f, 32769, f < 18 ? F : N);
    g_seen.clear();
    step(1, 32769, N);
    step(2, 1834, DF | B2);
    step(3, 1845, DF | B2);
    Check(g_seen.size() == 2 && g_seen[1].n == 3 && g_seen[1].perfect == 0,
          "frame 20 -> 1: a new round (history 1..3), not a 20-frame rollback");

    track::History h;
    for (uint32_t w = 1; w <= 10; ++w) h.Push(w);  // newest first: 10 9 8 ... 1
    h.DropNewest(3);
    Check(h.n == 7 && h.w[0] == 7 && h.w[6] == 1, "DropNewest(3) forgets the 3 newest");
    h.DropNewest(20);
    Check(h.n == 0, "DropNewest beyond the size empties it");
    printf("%s\n", g_fails ? "FAILED" : "all ok");
    return g_fails ? 1 : 0;
}
