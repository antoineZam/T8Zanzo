// Checks the evade rule run on a match (src/verdicts.*) on fake player structs read by the tracker and state::Read, as
// in game: each side's new frame at its own pass of the hook (P1's first, as at the start of most moves in Practice)
// and the two frame counters apart. The dummy's jab sidestepped by P1 is one evade, judged once a game frame; a jab
// that hits is one hit; a rollback withdraws the verdict given in the frames it plays again and the replay gives it
// again; other fighters (a player struct that changed) are judged from nothing, the move of the fighter gone left
// undecided. What MatchLeft counts, cleared at each call, and what each pass tells the defender's afterimage (an
// EVADE given, withdrawn, or that may still come; the anticipated verdict, 2 frames before the first active frame,
// and how it compares with the verdict; the cues: shown at the anticipated EVADE, taken away by a hit or the attack's
// end, shown at the verdict for a step begun after the decision).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <utility>

#include "../src/settings.h"
#include "../src/state.h"
#include "../src/verdicts.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

template <class T>
void Put(testing::FakePlayer& p, uint32_t offset, const T& v) {
    memcpy(p.mem + offset, &v, sizeof v);
}

bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

constexpr uint64_t kTicksPerSecond = 1'000'000;  // a tick a microsecond
constexpr uint32_t kStanding = 32769, kJab = 1552, kStep = 2264, kAtRest = 0xC00000, kHigh = 0xA00005;

// One side of the match, shown one game frame at a time: its frame counter, move, move frame and the fields the rule
// reads, where it stands (cm) and faces (degrees), in the player struct as the game keeps them.
struct Side {
    testing::FakePlayer p;
    uint32_t frame;
    uint8_t jab[0x448] = {};  // the jab's move record, active on its frame 10 (read by copy: no alignment needed)
    explicit Side(uint32_t firstFrame) : frame(firstFrame) {
        const uint32_t window[2] = {10, 10};
        memcpy(jab + state::kActiveWindow, window, sizeof window);
    }
    uintptr_t Address() const { return p.Address(); }
    void Show(uint32_t move, uint32_t moveFrame, uint32_t attack, uint32_t complexState, uint32_t outcome, float x,
              float y, float yaw) {
        p.Set(++frame, move, 0, moveFrame);
        const uintptr_t record = move == kJab ? reinterpret_cast<uintptr_t>(jab) : 0;
        Put(p, state::kCurrentMove, record);
        Put(p, state::kAttackType, attack);
        Put(p, state::kComplexState, complexState);
        Put(p, state::kHitOutcome, outcome);
        Put(p, state::kSimpleState, uint32_t{1});
        Put(p, state::kPosition, std::array<float, 3>{-y * state::kUnitsPerCm, 0.0F, x * state::kUnitsPerCm});
        Put(p, state::kFacing, -yaw * std::numbers::pi_v<float> / 180);
    }
    void Back(uint32_t frames) { frame -= frames; }  // a rollback: the next frame shown is a frame seen before
};

// The hook's passes: the tracker, state::Read, Latest and the verdicts, as main.cpp calls them.
struct Match {
    Side p1{500}, p2{7200};  // apart, as in Practice on 2026-12-16 (P1's counter starts again, P2's goes on)
    uintptr_t players[2] = {p1.Address(), p2.Address()};
    track::Tracker tracker{"TEST"};
    state::Latest latest;
    // What the passes told each side's afterimage of it as the defender: " ahead@8'(evaded) +ahead@8' | pending 4'..11"
    // (the anticipated verdict at P2's pass of game frame 8, and its cue: + shown, - taken away; 11: P1's pass of game
    // frame 11; the passes an EVADE could still come at, in runs).
    std::string seen[2], waits[2], from[2], last[2];
    uint64_t time = 0;  // when each pass begins: 10 ticks apart
    Match() { tracker.SetLogMoves(false); }
    void Pass(const std::string& at) {
        if (!tracker.Sample(players, game::Offsets{})) return;
        latest.Update(players, state::Read(players, tracker), time += 10);
        const verdicts::Defenders said = verdicts::OnFrame(latest, tracker);
        for (int s = 0; s < 2; ++s) {
            const verdicts::Defender& d = said[s];  // one optional checked once, as clang-tidy 18 wants
            if (d.anticipated) seen[s] += " ahead@" + at + "(" + evade::Name(d.anticipated->reason) + ")";
            for (const evade::Cue& c : d.cues)  // + shown, - taken away
                seen[s] += std::string(c.Shows() ? " +" : " -") + evade::Name(c.kind) + "@" + at +
                           (c.kind == evade::Cue::Kind::Refused ? std::string("(") + evade::Name(c.why) + ")" : "");
            if (!d.pending) {
                Waited(s);
            } else {
                if (from[s].empty()) from[s] = at;
                last[s] = at;
            }
        }
    }
    void Waited(int s) {  // a run of pending passes is over
        if (!from[s].empty()) waits[s] += " " + from[s] + (from[s] != last[s] ? ".." + last[s] : "");
        from[s].clear();
    }
    std::string Seen(int s) {
        Waited(s);
        std::string out = std::exchange(seen[s], std::string());
        if (!waits[s].empty()) out += " | pending" + std::exchange(waits[s], std::string());
        return out;
    }
    // A scene: the dummy (P2, at x 40 facing -x) jabs from frame 1, stands again from frame 21 (or `cut`); P1 (at x
    // -40, 80 cm away) sidesteps from frame `step` to `stop` (not included), `speed` cm a frame off the jab's axis,
    // then stands where it got to, and is hit from frame 10 on with `hit`.
    struct Scene {
        uint32_t step = 99;
        bool hit = false;
        uint32_t cut = 21, stop = 99;
        float speed = 6;
    };
    // Game frame k of a scene: P1, then (at the next pass) P2.
    void Frame(uint32_t k, const Scene& s) {
        const bool stepping = k >= s.step && k < s.stop;
        const float aside = k >= s.step ? s.speed * static_cast<float>(std::min(k, s.stop - 1) - s.step + 1) : 0;
        p1.Show(stepping ? kStep : kStanding, k, kAtRest, stepping ? 15 : 0, s.hit && k >= 10 ? 12 : 0, -40,
                600 + aside, 0);
        Pass(std::to_string(k));
        if (k < s.cut)
            p2.Show(kJab, k, kHigh, k < 10 ? 5 : 10, 0, 40, 600, 180);
        else
            p2.Show(kStanding, k - s.cut + 1, kAtRest, 0, 0, 40, 600, 180);
        Pass(std::to_string(k) + "'");
    }
};

}  // namespace

int wmain() {
    // The scenes below were written for the anticipated verdict 2 frames before the first active frame; the default is
    // 5 (the user's choice of 2026-12-19), so a Zanzo.ini of the test's says 2, as the block at the end says 0.
    {
        const std::filesystem::path ini = std::filesystem::temp_directory_path() / L"zanzo_verdicts_test_2.ini";
        std::ofstream(ini) << "evade_ahead = 2\n";
        std::string report;
        settings::Load(ini.wstring(), report);
        std::error_code gone;
        std::filesystem::remove(ini, gone);
        Check(settings::Current().evadeAhead == 2, "the scenes' evade_ahead 2 read:" + report);
    }
    Match m;
    for (uint32_t k = 1; k <= 21; ++k) m.Frame(k, {.step = 4});
    std::array<std::string, 4> said = verdicts::MatchLeft(kTicksPerSecond);
    Check(said[1].starts_with("EVADE P2 vs P1 judged=1 evaded=1 ") && Has(said[1], " just=1 withdrawn=0 frames=21"),
          "the dummy's jab sidestepped 6 frames before its first active frame: one just evade, 21 game frames judged "
          "once each though each came at two passes: " +
              said[1]);
    Check(Has(said[1], " not_stepping=0 out_of_range=0 just=1 ") && !Has(said[1], "in_line"),
          "the verdict's reasons only: the line is the anticipated verdict's: " + said[1]);
    Check(said[0].starts_with("EVADE P1 vs P2 judged=0 ") && Has(said[0], " frames=21"),
          "P1 attacked nothing: " + said[0]);
    Check(Has(said[1],
              " | EVADEs 1.0 frame(s) after the first active frame (0.0 in the window), 1 at most | the "
              "defender read at an earlier pass for 1 of 1 verdicts: waited 1 x 10.0 us (max 10.0)"),
          "how soon: the jab (active 10-10) evaded at the frame after its window, P1 (the defender) read at its own "
          "pass, 10 us before P2's pass paired them: " +
              said[1]);
    Check(Has(said[0], " | no EVADE | the defender read at an earlier pass for 0 of 0 verdicts"),
          "nothing given, nothing waited: " + said[0]);
    Check(said[3] ==
              "ANTICIPATE P2 vs P1 given=1 evaded=1 throw=0 homing=0 not_stepping=0 out_of_range=0 not_in_line=0 "
              "still_in_line=0 just=1 earliest=0 | of the 1 EVADEs: 1 confirmed by the verdict, 3.0 frame(s) sooner (3 "
              "at most); 0 hit, 0 blocked, 0 refused by the verdict, 0 ended before their first active frame | the "
              "verdict's EVADEs not anticipated (shown at the verdict): 0 (throw=0 homing=0 not_stepping=0 "
              "out_of_range=0 not_in_line=0 still_in_line=0 none given=0)",
          "anticipated 2 frames before the first active frame: a just evade, confirmed by the verdict's EVADE 3 "
          "frames later: " +
              said[3]);
    Check(said[2].starts_with("ANTICIPATE P1 vs P2 given=0 evaded=0 ") && Has(said[2], "of the 0 EVADEs"),
          "nothing anticipated for P1: " + said[2]);
    std::string seen = m.Seen(0);
    Check(seen == " ahead@8'(evaded) +ahead@8' | pending 4'..11" && m.Seen(1).empty(),
          "for P1's afterimage: shown at the anticipated verdict, at the pair of frame 8; an EVADE may come from the "
          "pair of P1's first frame of a step (P2's pass of frame 4) to the verdict, given at P2's pass of the frame "
          "after the window, which keeps it shown; nothing for P2:" +
              seen);
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=0 ") && Has(said[1], " frames=0"), "counted from 0 again: " + said[1]);

    for (uint32_t k = 1; k <= 21; ++k) m.Frame(k, {.hit = true});
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=1 evaded=0 ") && Has(said[1], " hit=1 "), "the jab hits P1 standing: a hit: " + said[1]);
    Check(Has(said[3], "given=1 evaded=0 throw=0 homing=0 not_stepping=1 ") && Has(said[3], "of the 0 EVADEs"),
          "anticipated: not stepping: " + said[3]);
    seen = m.Seen(0);
    Check(seen == " ahead@8'(not_stepping)", "a hit on P1 standing: no EVADE, none to wait for:" + seen);

    // A rollback: after frame 13, both sides play frames 11 to 13 again (P1 first, as their new frames come).
    for (uint32_t k = 1; k <= 13; ++k) m.Frame(k, {.step = 4});
    m.p1.Back(3);
    m.p2.Back(3);
    for (uint32_t k = 11; k <= 21; ++k) m.Frame(k, {.step = 4});
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=1 evaded=1 ") && Has(said[1], " withdrawn=1 frames=24"),
          "a rollback past the verdict (given at frame 11) withdraws it, the replay gives it again: one evade: " +
              said[1]);
    Check(
        Has(said[3], "given=1 evaded=1 ") && Has(said[3], "of the 1 EVADEs: 1 confirmed by the verdict, 3.0 frame(s) "),
        "the anticipated verdict (frame 8, not undone) counted once, with the verdict given again: " + said[3]);
    seen = m.Seen(0);
    Check(seen == " ahead@8'(evaded) +ahead@8' | pending 4'..11",
          "for P1's afterimage: the EVADE withdrawn at the pass the replay gives it again, its reveal at frame 8 "
          "standing (not undone): no cue:" +
              seen);
    // A rollback that undoes the reveal: after frame 9, both sides play frames 7 to 9 again.
    for (uint32_t k = 1; k <= 9; ++k) m.Frame(k, {.step = 4});
    m.p1.Back(3);
    m.p2.Back(3);
    for (uint32_t k = 7; k <= 21; ++k) m.Frame(k, {.step = 4});
    said = verdicts::MatchLeft(kTicksPerSecond);
    seen = m.Seen(0);
    Check(seen == " ahead@8'(evaded) +ahead@8' -withdrawn@7' ahead@8'(evaded) +ahead@8' | pending 4'..11" &&
              Has(said[3], "given=1 evaded=1 ") && Has(said[3], "of the 1 EVADEs: 1 confirmed by the verdict, "),
          "a rollback past the reveal: taken away, shown again by the replay's anticipated verdict, counted once:" +
              seen + " | " + said[3]);

    // The anticipated verdict and the rule: P1's step over at frame 8, before the decision (P1 standing 42 cm off the
    // axis then, 27.7 degrees): an anticipated EVADE and the rule's (the user's rule of 2026-12-18: a step during the
    // start-up is enough); P1 hit after an anticipated EVADE; P1's step begun at frame 9, after the decision (fast:
    // 45 degrees off at the first active frame): the rule's EVADE (JUST), not anticipated.
    for (uint32_t k = 1; k <= 21; ++k) m.Frame(k, {.step = 1, .stop = 8});
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=1 evaded=1 ") && Has(said[1], " not_stepping=0 ") && Has(said[3], "given=1 evaded=1 ") &&
              Has(said[3], " just=0 ") &&
              Has(said[3], "of the 1 EVADEs: 1 confirmed by the verdict, 3.0 frame(s) sooner (3 at most); 0 hit, ") &&
              Has(said[3], "the verdict's EVADEs not anticipated (shown at the verdict): 0 ("),
          "a step over before the decision: anticipated, the jab whiffed, the rule's EVADE too: " + said[1] + " | " +
              said[3]);
    seen = m.Seen(0);
    Check(seen == " ahead@8'(evaded) +ahead@8' | pending 1'..11",
          "for P1's afterimage: shown at the anticipated verdict, then the EVADE, waited for from P1's step:" + seen);
    for (uint32_t k = 1; k <= 21; ++k) m.Frame(k, {.step = 4, .hit = true});
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], " hit=1 ") && Has(said[3], "given=1 evaded=1 ") &&
              Has(said[3],
                  "of the 1 EVADEs: 0 confirmed by the verdict, 0.0 frame(s) sooner (0 at most); 1 hit, 0 blocked, 0 "
                  "refused by the verdict, 0 ended before their first active frame"),
          "P1 hit after an anticipated EVADE: " + said[3]);
    seen = m.Seen(0);
    Check(seen == " ahead@8'(evaded) +ahead@8' -refused@10'(hit) | pending 4'..10",
          "the hit seen at the pair of the first active frame: taken away there, no EVADE to wait for:" + seen);
    for (uint32_t k = 1; k <= 21; ++k) m.Frame(k, {.step = 9, .speed = 40});
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=1 evaded=1 ") && Has(said[1], " just=1 ") &&
              Has(said[3], "given=1 evaded=0 throw=0 homing=0 not_stepping=1 ") && Has(said[3], "of the 0 EVADEs: ") &&
              Has(said[3],
                  "the verdict's EVADEs not anticipated (shown at the verdict): 1 (throw=0 homing=0 not_stepping=1 "
                  "out_of_range=0 not_in_line=0 still_in_line=0 none "
                  "given=0)"),
          "a step begun after the decision: the rule's EVADE, not anticipated: " + said[1] + " | " + said[3]);
    seen = m.Seen(0);
    Check(seen == " ahead@8'(not_stepping) +verdict@11' | pending 9'..11",
          "for P1's afterimage: not stepping at the decision, shown at the EVADE, waited for from P1's step:" + seen);

    // The jab cut at its frame 9 (P2 stands again), after its anticipated verdict (frame 8), before its first active
    // frame (10): no verdict, the anticipated one left unanswered.
    for (uint32_t k = 1; k <= 12; ++k) m.Frame(k, {.step = 4, .cut = 9});
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=0 ") && Has(said[3], "given=1 evaded=1 ") &&
              Has(said[3],
                  "of the 1 EVADEs: 0 confirmed by the verdict, 0.0 frame(s) sooner (0 at most); 0 hit, 0 blocked, 0 "
                  "refused by the verdict, 1 ended before their first active frame"),
          "the jab cut after its anticipated verdict: counted as ended before its first active frame: " + said[3]);
    seen = m.Seen(0);
    Check(seen == " ahead@8'(evaded) +ahead@8' -ended@9' | pending 4'..9",
          "for P1's afterimage: shown at the anticipated verdict, taken away at the jab's end:" + seen);

    // Other fighters: P2's player struct changes during the jab's active frame. Nothing of the jab is judged, whereas
    // the same judge would have decided it, cut inside its window.
    for (uint32_t k = 1; k <= 10; ++k) m.Frame(k, {.step = 4});
    Side other(900);
    m.players[1] = other.Address();
    m.p1.Show(kStep, 11, kAtRest, 15, 0, -40, 650, 0);
    m.Pass("11");
    other.Show(kStanding, 1, kAtRest, 0, 0, 40, 600, 180);
    m.Pass("1'");
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=0 ") && Has(said[3], "given=0 "),
          "a new player struct: the move of the fighter gone is not judged, its anticipated verdict not counted: " +
              said[1] + " | " + said[3]);
    seen = m.Seen(0);
    Check(seen == " ahead@8'(evaded) +ahead@8' | pending 4'..11",
          "nor waited for once that fighter is gone (its anticipated reveal left as it is: other fighters, a new "
          "match, end the echoes):" +
              seen);

    // evade_ahead = 0 (in a Zanzo.ini of the test's): no anticipated verdict, the EVADE shows the afterimage at the
    // verdict, as before the anticipation.
    const std::filesystem::path ini = std::filesystem::temp_directory_path() / L"zanzo_verdicts_test.ini";
    std::ofstream(ini) << "evade_ahead = 0\n";
    std::string report;
    settings::Load(ini.wstring(), report);
    Match n;
    for (uint32_t k = 1; k <= 21; ++k) n.Frame(k, {.step = 4});
    said = verdicts::MatchLeft(kTicksPerSecond);
    seen = n.Seen(0);
    std::error_code gone;
    std::filesystem::remove(ini, gone);
    Check(settings::Current().evadeAhead == 0 && Has(said[1], "judged=1 evaded=1 ") && Has(said[3], "given=0 ") &&
              Has(said[3],
                  "(shown at the verdict): 1 (throw=0 homing=0 not_stepping=0 out_of_range=0 not_in_line=0 "
                  "still_in_line=0 none given=1)") &&
              seen == " +verdict@11' | pending 4'..11",
          "evade_ahead 0: shown at the verdict, none anticipated:" + seen + " | " + said[3]);
    return testing::Verdict();
}
