#include "state.h"

#include <cmath>
#include <cstdio>
#include <numbers>

#include "log.h"
#include "mem.h"
#include "settings.h"

namespace zanzo::state {

namespace {

constexpr float kDegreesPerRadian = 180.0F / std::numbers::pi_v<float>;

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
const char* StateName(uint32_t complexState, const evade::Fighter& r) {
    switch (r.step) {
        case evade::Step::Sidestep:
            return "sidestep";
        case evade::Step::Sidewalk:
            return "sidewalk";
        case evade::Step::None:
            break;
    }
    switch (r.tracking) {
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

// Game thread only: each side's values last written in a STATE line, and at its frame before.
Fighter g_last[2], g_before[2];

}  // namespace

Sides Read(const uintptr_t players[2], const track::Tracker& tracker) {
    Sides out;
    for (int s = 0; s < 2; ++s) {
        if (!tracker.Fresh(s)) continue;
        const uintptr_t p = players[s];
        Fighter f{.player = p, .frame = tracker.Frame(s), .move = tracker.Move(s), .moveFrame = tracker.MoveFrame(s)};
        if (!Rd(p + kAttackType, f.attackType) || !Rd(p + kHitOutcome, f.hitOutcome) ||
            !Rd(p + kSimpleState, f.simpleState) || !Rd(p + kStun, f.stun) || !Rd(p + kComplexState, f.complexState) ||
            !Rd(p + kPosition, f.place.position) || !Rd(p + kFacing, f.place.facing))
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

void Latest::Update(const uintptr_t players[2], const Sides& now) {
    for (int s = 0; s < 2; ++s) {
        std::optional<Fighter>& kept = sides_[s];
        if (now[s])
            kept = now[s];
        else if (kept && kept->player != players[s])
            kept.reset();
    }
}

bool Changed(const Fighter& before, const Fighter& now) {
    Fighter a = before, b = now;
    a.frame = b.frame = a.moveFrame = b.moveFrame = 0;
    a.place = b.place = Place{};
    return !(a == b);
}

evade::Fighter ForRule(const Fighter& f) {
    const float* at = f.place.position;  // -y, z, x; 0 - v rather than -v below: a log shows no -0
    return {.move = f.move,
            .moveFrame = f.moveFrame,
            .activeStart = f.activeStart,
            .activeEnd = f.activeEnd,
            .attack = evade::AttackOf(f.attackType),
            .tracking = evade::TrackingOf(f.complexState),
            .step = evade::StepOf(f.complexState),
            .contact = evade::ContactOf(f.hitOutcome),
            .x = at[2] / kUnitsPerCm,
            .y = 0 - at[0] / kUnitsPerCm,
            .yaw = 0 - f.place.facing * kDegreesPerRadian,
            .facingKnown = std::isfinite(f.place.facing)};
}

bool FirstActive(const Fighter& before, const Fighter& now) {
    const bool past = now.activeStart > 0 && now.moveFrame >= now.activeStart;
    return past && !(before.move == now.move && before.moveFrame >= now.activeStart);
}

std::string Describe(const Fighter& f) {
    const evade::Fighter r = ForRule(f);
    char b[256];
    snprintf(b, sizeof b,
             "move %u@%u active %u-%u | attack %s (%#x) | state %u (%s) | outcome %u (%s) | simple %u | stun %#x",
             f.move, f.moveFrame, f.activeStart, f.activeEnd, AttackName(r.attack), f.attackType, f.complexState,
             StateName(f.complexState, r), f.hitOutcome, ContactName(r.contact), f.simpleState, f.stun);
    return b;
}

std::string Where(int s, const Fighter& f, const std::optional<Fighter>& other) {
    const evade::Fighter me = ForRule(f);
    char b[128];
    snprintf(b, sizeof b, "at %.1f %.1f cm facing %.1f deg", me.x, me.y, me.yaw);
    std::string out = b;
    if (other) {
        const evade::Fighter them = ForRule(*other);
        snprintf(b, sizeof b, " | P%d %.0f cm away, %.1f deg off P%d's facing (P%d %.1f off P%d's)", 2 - s,
                 evade::Distance(me, them), evade::AngleOff(me, them), s + 1, s + 1, evade::AngleOff(them, me), 2 - s);
        out += b;
    }
    return out;
}

void OnFrame(const Sides& now, const Latest& latest) {
    if (!settings::Current().logState) return;
    for (int s = 0; s < 2; ++s) {
        const std::optional<Fighter>& f = now[s];
        if (!f) continue;
        const bool active = FirstActive(g_before[s], *f);
        g_before[s] = *f;
        if (!active && !Changed(g_last[s], *f)) continue;  // a new player struct is a change
        g_last[s] = *f;
        Log("STATE P%d frame %u%s: %s | %s", s + 1, f->frame, active ? " (first active frame)" : "",
            Describe(*f).c_str(), Where(s, *f, latest[1 - s]).c_str());
    }
}

}  // namespace zanzo::state
