// The input words as the MOVE lines show them: directions first (n when none), then the buttons (+1, +2, +3, +4),
// then any other bit in hex. And J1's trigger: up or down alone, after a frame with neither (a sidestep tap).
#include <initializer_list>

#include "../src/track.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

int wmain() {
    using track::Show;
    Check(Show(0) == "n", "nothing held: n");
    Check(Show(track::DOWN | track::FORWARD | track::BUTTON_2) == "df+2", "df+2");
    Check(Show(track::BUTTON_1) == "n+1", "button 1 (0x4000): n+1");
    Check(Show(track::BACK | track::BUTTON_3) == "b+3", "b+3");
    Check(Show(track::BUTTON_1 | track::BUTTON_2) == "n+1+2", "buttons 1 and 2 together: n+1+2");
    Check(Show(track::DOWN | track::BUTTON_4) == "d+4", "button 4 (0x2000): d+4");
    Check(Show(track::UP | 0x40) == "u+0x40", "a bit not named in hex: " + Show(track::UP | 0x40));

    // The sidestep tap (J1's trigger), on histories pushed oldest first.
    auto tap = [](std::initializer_list<uint32_t> oldestFirst) {
        track::History h;
        for (uint32_t w : oldestFirst) h.Push(w);
        return track::SidestepTap(h);
    };
    using track::BACK, track::DOWN, track::FORWARD, track::UP, track::BUTTON_2;
    Check(tap({0, UP}), "n then u: a tap");
    Check(tap({0, DOWN}), "n then d: a tap");
    Check(tap({FORWARD, DOWN | BUTTON_2}), "f then d+2: a tap (a button does not matter)");
    Check(!tap({UP, UP}), "u held: not a new tap");
    Check(!tap({DOWN, UP}), "d then u: not a tap (up or down already held)");
    Check(!tap({0, UP | FORWARD}), "n then uf: not a sidestep");
    Check(!tap({0, DOWN | BACK}), "n then db: not a sidestep");
    Check(!tap({0, UP | DOWN}), "n then u and d together: not a tap");
    Check(!tap({UP}), "one frame only: not judged");
    Check(!tap({0, 0}), "neutral: nothing");
    return testing::Verdict();
}
