#pragma once
#include <array>
#include <string>

#include "state.h"
#include "track.h"

// The evade rule (src/evade.*) run on the match, in the log only for now (detection step 5: the afterimage does not
// wait for it yet). A judge for each direction, P1 attacking P2 and P2 attacking P1, fed once a game frame with both
// sides' readings of that frame (state::Latest::Paired: each side's new frame comes at its own pass of the hook, and
// the judge counts the frames it is fed), with the thresholds of Zanzo.ini in force (re-read when saved). A rollback
// undoes the frames it plays again in both judges; other fighters (a player struct that changed) start both again.
// With log_evade: an EVADE or NO_EVADE line for each attack whose active window began (evade::Describe), an
// EVADE_WITHDRAWN line when a rollback undoes one, their counts at the end of the match.
namespace zanzo::verdicts {

// Game thread, at each pass of the hook, after state::Read and Latest::Update.
void OnFrame(const state::Latest& latest, const track::Tracker& tracker);

// Watch thread, when the match is left: for each direction, "P2 vs P1 judged=12 evaded=3 throw=0 homing=0 hit=5
// blocked=2 not_stepping=2 out_of_range=0 not_in_line=0 still_in_line=0 just=1 withdrawn=0 frames=12139": the match's
// verdicts by reason (a withdrawn one not counted), of the game frames judged. Counted from 0 again.
std::array<std::string, 2> MatchLeft();

}  // namespace zanzo::verdicts
