// A match's start and end as the watch thread sees them every 100 ms: the start once P1's frame counter moves, not on
// a counter left over from the screen before (seen in game on 2026-12-14: 417 during the loading, then 0, then 1,
// and the match was started twice); a pause or a new round does not start it again.
#include "../src/game.h"
#include "testing.h"

using namespace zanzo;
using Event = game::MatchClock::Event;
using testing::Check;

int wmain() {
    game::MatchClock c;
    Check(c.See(false, 0) == Event::None, "no players: nothing");

    // The match of 2026-12-14: the players there at the loading with the counter of the screen before.
    Check(c.See(true, 417) == Event::Found, "players with a counter left over: found, not started");
    Check(c.See(true, 417) == Event::None, "the counter stands still: not started");
    Check(c.See(true, 0) == Event::None, "the counter at 0: not started");
    Check(c.See(true, 1) == Event::Started, "the counter moves: started");
    Check(c.See(true, 7) == Event::None, "it goes on: started once");
    Check(c.See(true, 7) == Event::None, "a pause (the counter stands still)");
    Check(c.See(true, 8) == Event::None, "after the pause: not started again");
    Check(c.See(true, 1) == Event::None, "a new round (the counter starts again): not started again");
    Check(c.See(false, 0) == Event::Left, "the players gone: left");
    Check(c.See(false, 0) == Event::None, "still gone: nothing more");

    // The first match of the day: the counter at 0 when the players appear, at 2 when the watch thread looks again.
    Check(c.See(true, 0) == Event::Found, "players with the counter at 0: found");
    Check(c.See(true, 2) == Event::Started, "the counter at 2: started");

    // The same players, the counter back to 0, then moving again (a rematch without leaving): started again.
    Check(c.See(true, 0) == Event::None, "the counter back to 0: stopped");
    Check(c.See(true, 5) == Event::Started, "moving again: started again");
    return testing::Verdict();
}
