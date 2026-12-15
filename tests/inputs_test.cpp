// The input words as the MOVE lines show them: directions first (n when none), then the buttons (+1, +2, +3, +4),
// then any other bit in hex.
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
    return testing::Verdict();
}
