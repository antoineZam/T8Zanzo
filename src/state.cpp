#include "state.h"

#include <cstdio>

#include "evade.h"
#include "log.h"
#include "mem.h"
#include "settings.h"

namespace zanzo::state {

namespace {

const char* AttackName(evade::Attack a) {
    switch (a) {
        case evade::Attack::None:
            return "none";
        case evade::Attack::High:
            return "high";
        case evade::Attack::Mid:
            return "mid";
        case evade::Attack::Low:
            return "low";
        case evade::Attack::SpecialMid:
            return "special mid";
        case evade::Attack::Unblockable:
            return "unblockable";
        case evade::Attack::Throw:
            return "throw";
    }
    return "?";
}

// The complex state as the rule reads it: a step for the defender, else how the move tracks for the attacker.
const char* StateName(uint32_t complexState) {
    switch (evade::StepOf(complexState)) {
        case evade::Step::Sidestep:
            return "sidestep";
        case evade::Step::Sidewalk:
            return "sidewalk";
        case evade::Step::None:
            break;
    }
    switch (evade::TrackingOf(complexState)) {
        case evade::Tracking::Homing:
            return "homing";
        case evade::Tracking::Linear:
            return "linear";
        case evade::Tracking::Unknown:
            break;
    }
    return complexState == 16 ? "recovering" : "other";
}

const char* ContactName(evade::Contact c) {
    switch (c) {
        case evade::Contact::None:
            return "none";
        case evade::Contact::Blocked:
            return "blocked";
        case evade::Contact::Hit:
            return "hit";
    }
    return "?";
}

// Game thread only: each side's values last written in a STATE line.
Fighter g_last[2];

}  // namespace

Sides Read(const uintptr_t players[2], const track::Tracker& tracker) {
    Sides out;
    for (int s = 0; s < 2; ++s) {
        if (!tracker.Fresh(s)) continue;
        const uintptr_t p = players[s];
        Fighter f{.player = p, .frame = tracker.Frame(s), .move = tracker.Move(s), .moveFrame = tracker.MoveFrame(s)};
        if (!Rd(p + kAttackType, f.attackType) || !Rd(p + kHitOutcome, f.hitOutcome) ||
            !Rd(p + kSimpleState, f.simpleState) || !Rd(p + kStun, f.stun) || !Rd(p + kComplexState, f.complexState))
            continue;
        uint32_t window[2] = {};
        if (SafeCopy(window, RdOr<uintptr_t>(p + kCurrentMove, 0) + kActiveWindow, sizeof window)) {
            f.activeStart = window[0];
            f.activeEnd = window[1];
        }
        out[s] = f;
    }
    return out;
}

bool Changed(const Fighter& before, const Fighter& now) {
    Fighter a = before, b = now;
    a.frame = b.frame = a.moveFrame = b.moveFrame = 0;
    return !(a == b);
}

std::string Describe(const Fighter& f) {
    char b[256];
    snprintf(b, sizeof b,
             "move %u@%u active %u-%u | attack %s (%#x) | state %u (%s) | outcome %u (%s) | simple %u | stun %#x",
             f.move, f.moveFrame, f.activeStart, f.activeEnd, AttackName(evade::AttackOf(f.attackType)), f.attackType,
             f.complexState, StateName(f.complexState), f.hitOutcome, ContactName(evade::ContactOf(f.hitOutcome)),
             f.simpleState, f.stun);
    return b;
}

void OnFrame(const Sides& now) {
    if (!settings::Current().logState) return;
    for (int s = 0; s < 2; ++s) {
        const std::optional<Fighter>& f = now[s];
        if (!f || !Changed(g_last[s], *f)) continue;  // a new player struct is a change
        g_last[s] = *f;
        Log("STATE P%d frame %u: %s", s + 1, f->frame, Describe(*f).c_str());
    }
}

}  // namespace zanzo::state
