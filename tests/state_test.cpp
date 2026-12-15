// Checks the reading of the evade rule's fields (src/state.*) on a fake player struct at the offsets measured in game:
// the values read, the active window through the move record (0-0 without one), an address that cannot be read, a
// change that is only the move frame, and what a STATE line says of a jab, a sidestep, a hit, a throw tried.
#include <cstring>
#include <string>

#include "../src/state.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

void Put(testing::FakePlayer& p, uint32_t offset, uint32_t v) { memcpy(p.mem + offset, &v, sizeof v); }

bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

}  // namespace

int wmain() {
    const game::Offsets o;
    testing::FakePlayer p;
    alignas(8) uint8_t record[0x448] = {};  // a move record: active frames 10 to 10, as Reina's jab in game
    const uint32_t window[2] = {10, 10};
    memcpy(record + state::kActiveWindow, window, sizeof window);
    const auto recordAt = reinterpret_cast<uintptr_t>(record);
    memcpy(p.mem + state::kCurrentMove, &recordAt, sizeof recordAt);
    p.Set(1200, 1552, 0x4000, 3);
    Put(p, state::kAttackType, 0xA00005);  // at an odd byte, as in game
    Put(p, state::kComplexState, 5);
    Put(p, state::kSimpleState, 3);

    state::Fighter f;
    Check(state::Read(p.Address(), o, f) && f.move == 1552 && f.moveFrame == 3 && f.attackType == 0xA00005 &&
              f.complexState == 5 && f.simpleState == 3 && f.hitOutcome == 0 && f.activeStart == 10 &&
              f.activeEnd == 10,
          "a jab: its values, its active window through the move record");
    std::string text = state::Describe(f);
    Check(Has(text, "move 1552@3 active 10-10") && Has(text, "attack high (0xa00005)") &&
              Has(text, "state 5 (linear)") && Has(text, "outcome 0 (none)"),
          "what a STATE line says of it: " + text);

    state::Fighter later = f;
    later.moveFrame = 4;
    Check(!state::Changed(f, later), "the move frame alone is not a change");
    later.complexState = 10;
    Check(state::Changed(f, later), "a new state is one");

    memset(p.mem + state::kCurrentMove, 0, sizeof recordAt);  // no move record
    Put(p, state::kAttackType, 0xC00000);
    Put(p, state::kComplexState, 15);
    Put(p, state::kHitOutcome, 10);
    Check(state::Read(p.Address(), o, f) && f.activeStart == 0 && f.activeEnd == 0, "no move record: window 0-0");
    text = state::Describe(f);
    Check(Has(text, "attack none (0xc00000)") && Has(text, "state 15 (sidestep)") && Has(text, "outcome 10 (hit)"),
          "at rest, sidestepping, hit (10, as seen in game): " + text);
    Put(p, state::kComplexState, 1);
    Put(p, state::kHitOutcome, 1);
    bool read = state::Read(p.Address(), o, f);  // before the messages below, which show what it read
    text = state::Describe(f);
    Check(read && Has(text, "state 1 (homing)") && Has(text, "outcome 1 (blocked)"),
          "a throw tried homes in; a block: " + text);
    Put(p, state::kComplexState, 16);
    read = state::Read(p.Address(), o, f);
    text = state::Describe(f);
    Check(read && Has(text, "state 16 (recovering)"), "16: recovering: " + text);

    Check(!state::Read(0x10, o, f), "an address that cannot be read: false");
    return testing::Verdict();
}
