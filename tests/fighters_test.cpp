// Who holds a side: the holder keeps it while it ticks; another actor takes it once the holder has been quiet for
// kHoldMs, or at once when it was built at the holder's address (as between character select and the match, seen
// in game on 2026-12-14: the match's P1 at the address of the select screen's, which held its side).
#include "../src/fighters.h"
#include "testing.h"

using namespace zanzo;
using fighters::Holder;
using fighters::Identity;
using testing::Check;

namespace {

Identity Make(uintptr_t obj, int32_t index, uint64_t name) {
    Identity id;
    id.obj = obj;
    id.index = index;
    id.name = name;
    return id;
}

}  // namespace

int wmain() {
    constexpr uint64_t kHold = Holder::kHoldMs;
    const Identity select = Make(0x1e50014e010, 4100, 0x7fffcf8d'00001234);  // the select screen's fighter
    const Identity match = Make(0x1e50014e010, 4321, 0x7fffc7ca'00001234);   // the match's, at the same address
    const Identity other = Make(0x1e3d8a20080, 4200, 0x7fffc7cf'00001234);   // another actor

    Holder h;
    Check(h.See(select, 1000) == Holder::Seen::Taken, "the first actor takes the side");
    Check(h.See(select, 1016) == Holder::Seen::Holder, "the holder ticks again: still the holder");
    Check(h.See(other, 1100) == Holder::Seen::Busy, "another actor while the holder ticks: busy");
    Check(h.See(match, 1120) == Holder::Seen::Taken, "a new actor at the holder's address takes it at once");
    Check(h.See(match, 1136) == Holder::Seen::Holder, "then it is the holder");

    Identity renamed = match;
    renamed.index = 5000;
    Check(h.See(renamed, 1140) == Holder::Seen::Taken, "same address and name, another index: a new actor");

    Check(h.See(other, 1140 + kHold - 1) == Holder::Seen::Busy, "another actor just before the hold ends: busy");
    Check(h.See(other, 1140 + kHold) == Holder::Seen::Taken, "another actor once the holder is quiet: taken");
    Check(h.See(renamed, 1141 + kHold) == Holder::Seen::Busy, "the old holder back while the new one ticks: busy");
    return testing::Verdict();
}
