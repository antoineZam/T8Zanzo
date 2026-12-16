// The tracker on a frame counter that goes back (rollback: the game plays some frames again) and on a new round:
// the inputs before the frames played again are kept (a sidestep tap is not lost), the frames played again count
// once, with the inputs of their new play; a new round starts a new history. And what it read of each side at its
// newest frame, fresh or not, and how many frames a rollback plays again.
#include "../src/track.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

constexpr uint32_t N = 0, UP = track::UP, DOWN = track::DOWN, kNeutralMove = 32769;

}  // namespace

int wmain() {
    testing::FakeMatch m;
    const track::History& h = m.tracker.Inputs(0);
    auto step = [&](uint32_t frame, uint32_t input) {
        m.p1.Set(frame, kNeutralMove, input);
        m.p2.Set(frame, kNeutralMove, N);
        m.Sample();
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

    // What it read of each side at its newest frame, for every reader of the frame: a new frame is fresh, the same
    // frame again is not, a frame played again after a rollback is, with what the replay shows.
    const track::Tracker& t = m.tracker;
    m.p1.Set(4, 1552, N, 1);
    m.Sample();  // P2 still on frame 3
    Check(
        t.Fresh(0) && t.Frame(0) == 4 && t.Move(0) == 1552 && t.MoveFrame(0) == 1 && t.Replayed(0) == 0 && !t.Fresh(1),
        "P1's new frame: fresh, with its frame, move and move frame, nothing played again; P2's frame again: not "
        "fresh");
    m.Sample();
    Check(!t.Fresh(0) && !t.Fresh(1) && t.Move(0) == 1552, "nothing new: no side fresh, the values kept");
    m.p1.Set(3, 2264, N, 1);
    m.Sample();
    Check(t.Fresh(0) && t.Frame(0) == 3 && t.Move(0) == 2264 && t.Replayed(0) == 2,
          "frame 3 played again with another move: fresh, frames 3 and 4 played again");
    m.p1.Set(4, 2264, N, 2);
    m.Sample();
    Check(t.Fresh(0) && t.Replayed(0) == 0, "frame 4 after it: a new frame again, nothing more played again");
    m.p1.Set(1, 32769, N, 1);
    m.Sample();
    Check(t.Fresh(0) && t.Replayed(0) == 0, "frame 4 -> 1: a new round, not a rollback");

    track::History d;
    for (uint32_t w = 1; w <= 10; ++w) d.Push(w);  // newest first: 10 9 8 ... 1
    d.DropNewest(3);
    Check(d.n == 7 && d.w[0] == 7 && d.w[6] == 1, "DropNewest(3) forgets the 3 newest");
    d.DropNewest(20);
    Check(d.n == 0, "DropNewest beyond the size empties it");
    return testing::Verdict();
}
