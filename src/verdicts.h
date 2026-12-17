#pragma once
#include <array>
#include <optional>
#include <string>

#include "evade.h"
#include "state.h"
#include "track.h"

// The evade rule (src/evade.*) run on the match: a judge for each direction, P1 attacking P2 and P2 attacking P1, fed
// once a game frame with both sides' readings of that frame (state::Latest::Paired: each side's new frame comes at its
// own pass of the hook, and the judge counts the frames it is fed), with the thresholds of Zanzo.ini in force (re-read
// when saved). A rollback undoes the frames it plays again in both judges; other fighters (a player struct that
// changed) start both again. What each pass decided goes to the afterimage (src/ghosts.*). With log_evade: an EVADE
// or NO_EVADE line for each attack whose active window began (evade::Describe), an EVADE_WITHDRAWN line when a
// rollback undoes one, their counts at the end of the match. With evade_ahead too, the anticipated verdict on each
// attack (in the log only for now): an ANTICIPATE line when it is given, an ANTICIPATED line when the attack's
// window is over or the attack ended before it (what it did, what the rule said), their counts at the end of the match.
namespace zanzo::verdicts {

// What the rule said at one pass of a fighter as the defender, for its afterimage.
struct Defender {
    std::optional<evade::Verdict> evaded;  // an EVADE on the other side's attack, given at this pass
    bool withdrawn = false;                // an EVADE on it withdrawn by a rollback at this pass (before `evaded`)
    bool pending = false;                  // an EVADE on it may still come (evade::Judge::Pending)
    // The anticipated verdict on the other side's attack, given at this pass (in the log only for now: the
    // afterimage does not take it).
    std::optional<evade::Anticipation> anticipated;
};
using Defenders = std::array<Defender, 2>;  // [d]: side d as the defender

// Game thread, at each pass of the hook, after state::Read and Latest::Update.
Defenders OnFrame(const state::Latest& latest, const track::Tracker& tracker);

// Watch thread, when the match is left, the lines of its STATS. For each direction:
// - "EVADE P2 vs P1 judged=12 evaded=3 throw=0 homing=0 hit=5 blocked=2 not_stepping=2 out_of_range=0 not_in_line=0
//   still_in_line=0 just=1 withdrawn=0 frames=12139": the match's verdicts by reason (a withdrawn one not counted), of
//   the game frames judged; then how soon they came: " | EVADEs 1.0 frame(s) after the first active frame (0.0 in the
//   window), 1 at most" (the afterimage is shown at that pass), " | the defender read at an earlier pass for 3 of 12
//   verdicts: waited 3 x 5.1 us (max 9.0)" (the pair waiting for the attacker's reading of the frame;
//   `ticksPerSecond`: the clock of Latest::Update);
// - then "ANTICIPATE P2 vs P1 given=12 evaded=4 throw=0 homing=0 not_stepping=7 out_of_range=0 not_in_line=0
//   still_in_line=1 just=1 earliest=0 | of the 4 EVADEs: 3 whiffed, 1 hit, 0 blocked, 0 ended before their first
//   active frame; 3 also EVADEs of the rule, 3.0 frame(s) sooner (3 at most) | the rule's EVADEs not anticipated: 0":
//   the anticipated verdicts by reason (the frames ahead: evade_ahead, fewer for the `earliest`), what the attacks
//   they would reveal then did, and how they compare with the rule's verdicts.
// Counted from 0 again.
std::array<std::string, 4> MatchLeft(uint64_t ticksPerSecond);

}  // namespace zanzo::verdicts
