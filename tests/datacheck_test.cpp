// The player data check (safe mode on an unknown TEKKEN build): right data is judged good, data read at offsets
// that moved (a move frame that stays 0, or that does not follow the moves) is judged bad, too little is not judged.
#include <cstdint>
#include <cstdio>
#include <string>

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
    // Zanzo.checked: the unknown builds an earlier launch found right.
    const uint32_t stamp = 0x6b0a1234;
    const uint64_t size = 0xa7b0000;
    Check(!track::Checked("", stamp, size), "no file: not checked");
    std::string text = track::WithChecked("", stamp, size, "2026-12-20");
    Check(text == "0x6b0a1234 0xa7b0000 2026-12-20\n", "a build remembered on one line: " + text);
    Check(track::Checked(text, stamp, size), "then checked");
    Check(!track::Checked(text, stamp, size + 0x1000) && !track::Checked(text, stamp + 1, size),
          "another stamp or image size: not checked (a new build of the game)");
    Check(track::WithChecked(text, stamp, size, "2026-12-21") == text, "remembered once");
    Check(track::Checked("# a note\r\n0x6b0a1234 0xa7b0000 2026-12-20\r\n", stamp, size),
          "Windows line ends and other lines read");
    Check(!track::Checked("0x6b0a1234\nnonsense 12\n", stamp, size), "a broken line names no build");
    std::string many;
    for (uint32_t i = 0; i < 10; ++i) many = track::WithChecked(many, i + 1, size, "d");
    Check(!track::Checked(many, 1, size) && !track::Checked(many, 2, size) && track::Checked(many, 3, size) &&
              track::Checked(many, 10, size),
          "the 8 newest kept");
    const std::string two = track::WithChecked(text, stamp + 1, size, "2026-12-21");
    const std::string one = track::WithoutChecked(two, stamp, size);
    Check(!track::Checked(one, stamp, size) && track::Checked(one, stamp + 1, size),
          "a build found wrong since forgotten, the others kept");
    return testing::Verdict();
}
