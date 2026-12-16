// Checks the reading of the evade rule's fields (src/state.*) on fake player structs at the offsets measured in game,
// on top of what the tracker read of the same frame: the values read, the active window through the move record (0-0
// without one), a side without a new frame or whose struct cannot be read, a change that is only the frame, and what
// a STATE line says of a jab, a sidestep, a hit, a throw tried.
#include <cstring>
#include <string>

#include "../src/state.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

void Put(testing::FakePlayer& p, uint32_t offset, uint32_t v) { memcpy(p.mem + offset, &v, sizeof v); }

bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

// A side as read, or a fighter of zeros (player 0) when nothing was read of it.
state::Fighter Of(const state::Sides& now, int side) { return now[side].value_or(state::Fighter{}); }

}  // namespace

int wmain() {
    testing::FakeMatch m;
    testing::FakePlayer& p = m.p1;
    const uintptr_t players[2] = {m.p1.Address(), m.p2.Address()};
    alignas(8) uint8_t record[0x448] = {};  // a move record: active frames 10 to 10, as Reina's jab in game
    const uint32_t window[2] = {10, 10};
    memcpy(record + state::kActiveWindow, window, sizeof window);
    const auto recordAt = reinterpret_cast<uintptr_t>(record);
    memcpy(p.mem + state::kCurrentMove, &recordAt, sizeof recordAt);
    Put(p, state::kAttackType, 0xA00005);  // at an odd byte, as in game
    Put(p, state::kComplexState, 5);
    Put(p, state::kSimpleState, 3);
    // P1 on a new frame of its jab (move frame 3), each time it is read.
    uint32_t frame = 1200;
    auto read = [&] {
        p.Set(++frame, 1552, 0x4000, 3);
        m.Sample();
        return state::Read(players, m.tracker);
    };

    m.p2.Set(1201, 32769, 0, 1);
    state::Sides now = read();
    const state::Fighter f = Of(now, 0);
    Check(f.player == players[0] && f.frame == 1201 && f.move == 1552 && f.moveFrame == 3 && f.attackType == 0xA00005 &&
              f.complexState == 5 && f.simpleState == 3 && f.hitOutcome == 0 && f.activeStart == 10 &&
              f.activeEnd == 10,
          "a jab: the tracker's frame, move and move frame, its values, its active window through the move record");
    std::string text = state::Describe(f);
    Check(Has(text, "move 1552@3 active 10-10") && Has(text, "attack high (0xa00005)") &&
              Has(text, "state 5 (linear)") && Has(text, "outcome 0 (none)"),
          "what a STATE line says of it: " + text);
    Check(Of(now, 1).move == 32769, "P2 read at its first frame");

    now = read();
    Check(now[0] && !now[1], "P2 shows the same frame again: nothing read of it");
    state::Fighter later = Of(now, 0);
    Check(!state::Changed(f, later), "a later frame of the same values is not a change");
    later.moveFrame = 4;
    Check(!state::Changed(f, later), "the move frame alone is not one either");
    later.complexState = 10;
    Check(state::Changed(f, later), "a new state is one");
    later = f;
    later.player += 8;
    Check(state::Changed(f, later), "another player struct is one");

    memset(p.mem + state::kCurrentMove, 0, sizeof recordAt);  // no move record
    Put(p, state::kAttackType, 0xC00000);
    Put(p, state::kComplexState, 15);
    Put(p, state::kHitOutcome, 10);
    now = read();
    Check(now[0] && Of(now, 0).activeStart == 0 && Of(now, 0).activeEnd == 0, "no move record: window 0-0");
    text = state::Describe(Of(now, 0));
    Check(Has(text, "attack none (0xc00000)") && Has(text, "state 15 (sidestep)") && Has(text, "outcome 10 (hit)"),
          "at rest, sidestepping, hit (10, as seen in game): " + text);
    Put(p, state::kComplexState, 1);
    Put(p, state::kHitOutcome, 1);
    text = state::Describe(Of(read(), 0));
    Check(Has(text, "state 1 (homing)") && Has(text, "outcome 1 (blocked)"),
          "a throw tried homes in; a block: " + text);
    Put(p, state::kComplexState, 16);
    text = state::Describe(Of(read(), 0));
    Check(Has(text, "state 16 (recovering)"), "16: recovering: " + text);

    const uintptr_t unreadable[2] = {players[0], 0x10};
    m.tracker.Sample(unreadable, game::Offsets{});
    now = state::Read(unreadable, m.tracker);
    Check(!now[1], "a struct that cannot be read: nothing read of it");
    return testing::Verdict();
}
