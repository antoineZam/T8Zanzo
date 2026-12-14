// The player data check (safe mode on an unknown TEKKEN build): right data is judged good, data read at offsets
// that moved (a move frame that stays 0, or that does not follow the moves) is judged bad, too little is not judged.
#include <cstdio>

#include "../src/track.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

// `frames` frames on both sides, a new move every `len` frames; the move frame is what `mf` makes of the frames
// spent in the move (1 on its first frame).
template <class F>
track::DataCheck Play(int frames, int len, F mf) {
    testing::FakeMatch m;
    for (int f = 1; f <= frames; ++f) {
        uint32_t move = 1000 + (f - 1) / len, inMove = static_cast<uint32_t>((f - 1) % len + 1);
        m.p1.Set(f, move, 0, mf(inMove, f));
        m.p2.Set(f, 32769, 0, mf(static_cast<uint32_t>(f), f));
        m.Sample();
    }
    return m.tracker.Check();
}

}  // namespace

int wmain() {
    auto right = [](uint32_t inMove, int) { return inMove; };
    track::DataCheck c = Play(1200, 20, right);
    printf("     right data: %s\n", track::Describe(c).c_str());
    Check(track::Judge(c) == track::DataVerdict::Good, "right data (frame +1, move frame 1 at each new move): good");
    Check(track::Judge(Play(200, 20, right)) == track::DataVerdict::NotYet, "a few seconds only: not judged yet");
    track::DataCheck zero = Play(1200, 20, [](uint32_t, int) { return 0u; });
    printf("     move frame always 0: %s\n", track::Describe(zero).c_str());
    Check(track::Judge(zero) == track::DataVerdict::Bad, "a move frame that stays 0 (offset moved onto padding): bad");
    track::DataCheck other = Play(1200, 20, [](uint32_t, int f) { return static_cast<uint32_t>(f * 7 % 50); });
    Check(track::Judge(other) == track::DataVerdict::Bad, "a move frame that does not follow the moves: bad");
    track::DataCheck late = Play(1200, 20, [](uint32_t inMove, int) { return inMove + 5; });
    Check(track::Judge(late) == track::DataVerdict::Bad, "a counter that does not start again at each move: bad");
    return testing::Verdict();
}
