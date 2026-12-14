// A match's start and end as the watch thread sees them every 100 ms: the start once P1's frame counter moves, not on
// a counter left over from the screen before (seen in game on 2026-12-14: 417 during the loading, then 0, then 1,
// and the match was started twice); then nothing until the players are gone: a pause, a new round, or the counter
// seen at 0 in the match (seen in game the same day: a second start 46 s into a match) does not start it again.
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

    // P1's counter seen at 0 in the match, then moving again: still the same match.
    Check(c.See(true, 0) == Event::None, "the counter at 0 in the match: nothing");
    Check(c.See(true, 1) == Event::None, "moving again: not started again");
    Check(c.See(true, 6) == Event::None, "and on: not started again");

    // The next match: the players gone, then back with the counter of the screen before (429 on 2026-12-14).
    Check(c.See(false, 0) == Event::Left, "the players gone: left");
    Check(c.See(true, 429) == Event::Found, "the next match: found, counter left over");
    Check(c.See(true, 0) == Event::None, "the counter at 0 during the loading: not started");
    Check(c.See(true, 1) == Event::Started, "the counter moves: the next match started");
    return testing::Verdict();
}
