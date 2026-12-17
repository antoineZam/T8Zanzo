// Checks the evade rule run on a match (src/verdicts.*) on fake player structs read by the tracker and state::Read, as
// in game: each side's new frame at its own pass of the hook (P1's first, as at the start of most moves in Practice)
// and the two frame counters apart. The dummy's jab sidestepped by P1 is one evade, judged once a game frame; a jab
// that hits is one hit; a rollback withdraws the verdict given in the frames it plays again and the replay gives it
// again; other fighters (a player struct that changed) are judged from nothing, the move of the fighter gone left
// undecided. What MatchLeft counts, cleared at each call, and what each pass tells the defender's afterimage (an
// EVADE given, withdrawn, or that may still come).
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>
#include <string>
#include <utility>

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
    // What the passes told each side's afterimage of it as the defender: " pending@10' EVADE@11'(1552)" (10': P2's
    // pass of game frame 10; 11: P1's pass of game frame 11).
    std::string seen[2];
    uint64_t time = 0;  // when each pass begins: 10 ticks apart
    Match() { tracker.SetLogMoves(false); }
    void Pass(const std::string& at) {
        if (!tracker.Sample(players, game::Offsets{})) return;
        latest.Update(players, state::Read(players, tracker), time += 10);
        const verdicts::Defenders said = verdicts::OnFrame(latest, tracker);
        for (int s = 0; s < 2; ++s) {
            const verdicts::Defender& d = said[s];  // one optional checked once, as clang-tidy 18 wants
            if (d.withdrawn) seen[s] += " withdrawn@" + at;
            if (d.evaded) seen[s] += " EVADE@" + at + "(" + std::to_string(d.evaded->move) + ")";
            if (d.pending) seen[s] += " pending@" + at;
        }
    }
    std::string Seen(int s) { return std::exchange(seen[s], std::string()); }
    // Game frame k of a scene: P1, then (at the next pass) P2. The dummy (P2, at x 40 facing -x) jabs from frame 1;
    // P1 (at x -40, 80 cm away) sidesteps from frame `step` on, 6 cm a frame off the jab's axis, or is hit from frame
    // 10 on (`hit`). Frame 21: the dummy stands again.
    void Frame(uint32_t k, uint32_t step, bool hit) {
        const bool stepping = k >= step;
        const float aside = stepping ? 6.0F * static_cast<float>(k - step + 1) : 0;
        p1.Show(stepping ? kStep : kStanding, k, kAtRest, stepping ? 15 : 0, hit && k >= 10 ? 12 : 0, -40, 600 + aside,
                0);
        Pass(std::to_string(k));
        if (k <= 20)
            p2.Show(kJab, k, kHigh, k < 10 ? 5 : 10, 0, 40, 600, 180);
        else
            p2.Show(kStanding, k - 20, kAtRest, 0, 0, 40, 600, 180);
        Pass(std::to_string(k) + "'");
    }
};

}  // namespace

int wmain() {
    Match m;
    for (uint32_t k = 1; k <= 21; ++k) m.Frame(k, 4, false);
    std::array<std::string, 2> said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "P2 vs P1 judged=1 evaded=1 ") && Has(said[1], " just=1 withdrawn=0 frames=21"),
          "the dummy's jab sidestepped 6 frames before its first active frame: one just evade, 21 game frames judged "
          "once each though each came at two passes: " +
              said[1]);
    Check(Has(said[0], "P1 vs P2 judged=0 ") && Has(said[0], " frames=21"), "P1 attacked nothing: " + said[0]);
    Check(Has(said[1],
              " | EVADEs 1.0 frame(s) after the first active frame (0.0 in the window), 1 at most | the "
              "defender read at an earlier pass for 1 of 1 verdicts: waited 1 x 10.0 us (max 10.0)"),
          "how soon: the jab (active 10-10) evaded at the frame after its window, P1 (the defender) read at its own "
          "pass, 10 us before P2's pass paired them: " +
              said[1]);
    Check(Has(said[0], " | no EVADE | the defender read at an earlier pass for 0 of 0 verdicts"),
          "nothing given, nothing waited: " + said[0]);
    std::string seen = m.Seen(0);
    Check(seen == " pending@10' pending@11 EVADE@11'(1552)" && m.Seen(1).empty(),
          "for P1's afterimage: an EVADE may come from the pair of the first active frame (P2's pass) to the verdict, "
          "given at P2's pass of the next frame; nothing for P2:" +
              seen);
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=0 ") && Has(said[1], " frames=0"), "counted from 0 again: " + said[1]);

    for (uint32_t k = 1; k <= 21; ++k) m.Frame(k, 99, true);
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=1 evaded=0 ") && Has(said[1], " hit=1 "), "the jab hits P1 standing: a hit: " + said[1]);
    seen = m.Seen(0);
    Check(seen.empty(), "a hit on P1 standing: no EVADE, none to wait for:" + seen);

    // A rollback: after frame 13, both sides play frames 11 to 13 again (P1 first, as their new frames come).
    for (uint32_t k = 1; k <= 13; ++k) m.Frame(k, 4, false);
    m.p1.Back(3);
    m.p2.Back(3);
    for (uint32_t k = 11; k <= 21; ++k) m.Frame(k, 4, false);
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=1 evaded=1 ") && Has(said[1], " withdrawn=1 frames=24"),
          "a rollback past the verdict (given at frame 11) withdraws it, the replay gives it again: one evade: " +
              said[1]);
    seen = m.Seen(0);
    Check(seen == " pending@10' pending@11 EVADE@11'(1552) withdrawn@11' EVADE@11'(1552)",
          "for P1's afterimage: the EVADE withdrawn at the pass the replay gives it again:" + seen);

    // Other fighters: P2's player struct changes during the jab's active frame. Nothing of the jab is judged, whereas
    // the same judge would have decided it, cut inside its window.
    for (uint32_t k = 1; k <= 10; ++k) m.Frame(k, 4, false);
    Side other(900);
    m.players[1] = other.Address();
    m.p1.Show(kStep, 11, kAtRest, 15, 0, -40, 650, 0);
    m.Pass("11");
    other.Show(kStanding, 1, kAtRest, 0, 0, 40, 600, 180);
    m.Pass("1'");
    said = verdicts::MatchLeft(kTicksPerSecond);
    Check(Has(said[1], "judged=0 "), "a new player struct: the move of the fighter gone is not judged: " + said[1]);
    seen = m.Seen(0);
    Check(seen == " pending@10' pending@11", "nor waited for once that fighter is gone:" + seen);
    return testing::Verdict();
}
