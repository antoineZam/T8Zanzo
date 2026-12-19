#include "evade.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <tuple>
#include <utility>

namespace zanzo::evade {

namespace {

struct Vec {
    double x = 0, y = 0;
};

Vec Between(const Fighter& from, const Fighter& to) { return {to.x - from.x, to.y - from.y}; }
double Length(Vec v) { return std::hypot(v.x, v.y); }
Vec Facing(double yawDegrees) {
    const double r = yawDegrees * std::numbers::pi / 180.0;
    return {std::cos(r), std::sin(r)};
}

// The angle between the axis and the direction, in degrees from 0 to 180 (0 when either has no length).
float Angle(Vec axis, Vec to) {
    const double la = Length(axis), lt = Length(to);
    if (la <= 0 || lt <= 0) return 0;
    const double cross = axis.x * to.y - axis.y * to.x, dot = axis.x * to.x + axis.y * to.y;
    return static_cast<float>(std::atan2(std::fabs(cross), dot) * 180.0 / std::numbers::pi);
}

bool IsAttack(const Fighter& a) {
    return a.attack != Attack::None && a.activeStart > 0 && a.activeEnd >= a.activeStart;
}

// What the rule's conditions are judged on, and the first that fails, in their order (C1, C3, C4, C5, C6): one order
// for the verdict and the anticipated verdict. The verdict knows the contact and does not judge the line; the
// anticipated verdict knows no contact yet and judges the line instead.
struct Facts {
    bool isThrow = false, homing = false;
    Contact contact = Contact::None;
    bool stepping = false;
    float distance = 0;
    bool line = false;  // C6 judged, on these angles
    float angleAtStart = 0, angleAtActive = 0;
};
Reason Decide(const Facts& f, const Rules& r) {
    if (f.isThrow) return Reason::Throw;
    if (f.homing) return Reason::Homing;
    if (f.contact == Contact::Hit) return Reason::Hit;
    if (f.contact == Contact::Blocked) return Reason::Blocked;
    if (!f.stepping) return Reason::NotStepping;
    if (r.maxDistance > 0 && f.distance > r.maxDistance) return Reason::OutOfRange;
    if (f.line && f.angleAtStart > r.startAngle) return Reason::NotInLine;
    if (f.line && f.angleAtActive < r.evadeAngle) return Reason::StillInLine;
    return Reason::Evaded;
}

// Where a fighter will be `k` times its move from `before` to `now` further on: its place and facing going on as they
// went (the turn taken the short way round).
Fighter Onward(const Fighter& before, const Fighter& now, float k) {
    Fighter f = now;
    f.x += (now.x - before.x) * k;
    f.y += (now.y - before.y) * k;
    if (now.facingKnown && before.facingKnown) f.yaw += std::remainder(now.yaw - before.yaw, 360.0F) * k;
    return f;
}

// What a log line says a verdict is: "JUST", "evaded", or why not.
const char* Said(Reason r, bool just) { return r == Reason::Evaded ? (just ? "JUST" : "evaded") : Name(r); }

}  // namespace

Attack AttackOf(uint32_t attackType) {
    switch (attackType) {
        case 0xA00005:
            return Attack::High;
        case 0x800002:
            return Attack::Mid;
        case 0x200001:
            return Attack::Low;
        case 0x600004:
            return Attack::SpecialMid;
        case 0xC00007:
            return Attack::Unblockable;
        case 0x60000A:
            return Attack::Throw;
        default:  // 0 (not an attack), 0xC00000 (recovering), unknown
            return Attack::None;
    }
}

Tracking TrackingOf(uint32_t complexState) {
    switch (complexState) {
        case 1:  // S_PLUS
        case 2:  // S
            return Tracking::Homing;
        case 0:  // F_MINUS: no tracking (also the plain state)
        case 3:  // A, C_MINUS, A_PLUS, C: the move realigns before it starts, then goes straight
        case 5:
        case 6:
        case 7:
        case 10:  // END1: after the start-up
            return Tracking::Linear;
        default:
            return Tracking::Unknown;
    }
}

Step StepOf(uint32_t complexState) {
    return complexState == 15 ? Step::Sidestep : complexState == 28 ? Step::Sidewalk : Step::None;
}

Contact ContactOf(uint32_t hitOutcome) {
    if (hitOutcome == 0) return Contact::None;
    if (hitOutcome == 1 || hitOutcome == 2) return Contact::Blocked;
    return Contact::Hit;  // hits, counter hits, juggles, screws, grounded hits, and any value not known
}

const char* Name(Attack a) {
    switch (a) {
        case Attack::None:
            return "none";
        case Attack::High:
            return "high";
        case Attack::Mid:
            return "mid";
        case Attack::Low:
            return "low";
        case Attack::SpecialMid:
            return "special mid";
        case Attack::Unblockable:
            return "unblockable";
        case Attack::Throw:
            return "throw";
    }
    return "?";
}

const char* Name(Tracking t) {
    switch (t) {
        case Tracking::Unknown:
            return "unknown";
        case Tracking::Linear:
            return "linear";
        case Tracking::Homing:
            return "homing";
    }
    return "?";
}

const char* Name(Step s) {
    switch (s) {
        case Step::None:
            return "none";
        case Step::Sidestep:
            return "sidestep";
        case Step::Sidewalk:
            return "sidewalk";
    }
    return "?";
}

const char* Name(Contact c) {
    switch (c) {
        case Contact::None:
            return "none";
        case Contact::Blocked:
            return "blocked";
        case Contact::Hit:
            return "hit";
    }
    return "?";
}

bool StepWatch::Feed(Step step, uint64_t frame) {
    if (step == Step::None) {
        since_.reset();
        return false;
    }
    if (since_) return false;  // the step goes on
    since_ = frame;
    return true;
}

void StepWatch::Rewind(uint64_t frame) {
    if (since_ && *since_ > frame) since_.reset();
}

float Distance(const Fighter& a, const Fighter& d) { return static_cast<float>(Length(Between(a, d))); }

float AngleOff(const Fighter& a, const Fighter& d) { return a.facingKnown ? Angle(Facing(a.yaw), Between(a, d)) : 0; }

const char* Name(Reason r) {
    switch (r) {
        case Reason::Evaded:
            return "evaded";
        case Reason::Throw:
            return "throw";
        case Reason::Homing:
            return "homing";
        case Reason::Hit:
            return "hit";
        case Reason::Blocked:
            return "blocked";
        case Reason::NotStepping:
            return "not_stepping";
        case Reason::OutOfRange:
            return "out_of_range";
        case Reason::NotInLine:
            return "not_in_line";
        case Reason::StillInLine:
            return "still_in_line";
    }
    return "?";
}

std::string Describe(const Verdict& v, const char* attacker, const char* defender) {
    char step[48] = "no step";
    if (v.stepLead >= 0) snprintf(step, sizeof step, "step %d frames before", v.stepLead);
    const Fighter& d = v.defender;
    const bool stepping = d.step != Step::None, attacking = d.attack != Attack::None;
    char b[320];
    snprintf(b, sizeof b,
             "%s %s vs %s move %u active %u-%u: distance %.0f, angle %.1f -> %.1f, %s -> %s | %s in move %u: %s%s"
             "simple %u%s%s",
             v.reason == Reason::Evaded ? "EVADE" : "NO_EVADE", attacker, defender, v.move, v.activeStart, v.activeEnd,
             v.distance, v.angleAtStart, v.angleAtActive, step, Said(v.reason, v.just), defender, d.move,
             stepping ? Name(d.step) : "", stepping ? ", " : "", d.simpleState, attacking ? ", attack " : "",
             attacking ? Name(d.attack) : "");
    return b;
}

std::string Describe(const Anticipation& a, const char* attacker, const char* defender) {
    char step[96] = "no step";
    if (a.stepLead >= 0)
        snprintf(step, sizeof step, "step %d frames before (stepping from move frame %u, %s)", a.stepLead,
                 a.steppedFrom, a.stepping ? "still" : "over");
    char b[320];
    snprintf(b, sizeof b,
             "ANTICIPATE %s vs %s move %u active %u-%u at move frame %u, %u frame(s) ahead%s: distance %.0f, angle "
             "%.1f -> %.1f now -> %.1f, %s -> %s",
             attacker, defender, a.move, a.activeStart, a.activeEnd, a.moveFrame, a.ahead,
             a.earliest ? " (the earliest)" : "", a.distance, a.angleAtStart, a.angleNow, a.angle, step,
             Said(a.reason, a.just));
    return b;
}

const char* Name(Cue::Kind k) {
    switch (k) {
        case Cue::Kind::Ahead:
            return "ahead";
        case Cue::Kind::Verdict:
            return "verdict";
        case Cue::Kind::Refused:
            return "refused";
        case Cue::Kind::Ended:
            return "ended";
        case Cue::Kind::Withdrawn:
            return "withdrawn";
    }
    return "?";
}

std::string Describe(const Cue& c, const char* attacker, const char* defender) {
    char b[160];
    const char* word = c.kind == Cue::Kind::Ahead ? "ANTICIPATE " : c.kind == Cue::Kind::Verdict ? "EVADE " : "";
    const int n = snprintf(b, sizeof b, "%s%s vs %s move %u (", word, attacker, defender, c.move);
    const size_t at = n > 0 ? std::min(static_cast<size_t>(n), sizeof b - 1) : 0;
    switch (c.kind) {
        case Cue::Kind::Ahead:
            snprintf(b + at, sizeof b - at, "%u frame(s) before its first active frame)", c.ahead);
            break;
        case Cue::Kind::Verdict:
            snprintf(b + at, sizeof b - at, "at the verdict)");
            break;
        case Cue::Kind::Refused:
            if (c.why == Reason::Hit || c.why == Reason::Blocked)
                snprintf(b + at, sizeof b - at, "%s after its anticipated EVADE)", Name(c.why));
            else
                snprintf(b + at, sizeof b - at, "the verdict: %s)", Name(c.why));
            break;
        case Cue::Kind::Ended:
            snprintf(b + at, sizeof b - at, "ended before its first active frame)");
            break;
        case Cue::Kind::Withdrawn:
            snprintf(b + at, sizeof b - at, "withdrawn by a rollback)");
            break;
    }
    return b;
}

bool Cues::Drop(uint32_t move) {
    for (int i = n_ - 1; i >= 0; --i) {
        if (!at_[i].Shows() || at_[i].move != move) continue;
        for (int j = i + 1; j < n_; ++j) at_[j - 1] = at_[j];
        --n_;
        return true;
    }
    return false;
}

std::string Outcome(const Anticipation& a, const Verdict* v, const char* attacker, const char* defender) {
    char b[256];
    const int n = snprintf(b, sizeof b, "ANTICIPATED %s vs %s move %u active %u-%u: %s %u frame(s) ahead -> ", attacker,
                           defender, a.move, a.activeStart, a.activeEnd, Said(a.reason, a.just), a.ahead);
    const size_t at = n > 0 ? std::min(static_cast<size_t>(n), sizeof b - 1) : 0;
    if (!v)
        snprintf(b + at, sizeof b - at, "the move ended before its first active frame");
    else
        snprintf(b + at, sizeof b - at, "%s; the verdict: %s (%s), %u frame(s) later",
                 v->contact == Contact::None ? "whiffed" : Name(v->contact),
                 v->reason == Reason::Evaded ? "EVADE" : "NO_EVADE", Said(v->reason, v->just), a.ahead + v->waited);
    return b;
}

void Judge::Open(const Fighter& a, const Fighter& d) {
    at_ = Attempt{};
    at_.on = true;
    at_.openedAt = frames_;
    at_.move = a.move;
    at_.lastFrame = a.moveFrame;
    at_.startA = a;
    at_.startD = d;
    at_.v.move = a.move;
    at_.v.activeStart = a.activeStart;
    at_.v.activeEnd = a.activeEnd;
    // The axis the move is thrown along: where A faces, or else the line to D, when it starts.
    at_.v.angleAtStart = AngleOff(a, d);
}

std::pair<float, float> Judge::Aim(const Fighter& a, const Fighter& d) const {
    // Where the hitboxes go: where A faces (a tracking move may have turned it), or else the axis of the start.
    const Vec axis = a.facingKnown ? Facing(a.yaw) : Between(at_.startA, at_.startD);
    return {Distance(a, d), Angle(axis, Between(a, d))};
}

void Judge::Activate(const Fighter& a, const Fighter& d) {
    at_.active = true;
    at_.activatedAt = frames_;
    std::tie(at_.v.distance, at_.v.angleAtActive) = Aim(a, d);
    // The step that counted: the one D is in at this frame (fed just before), or else the first seen since the move's
    // start (Stepped, at this frame too).
    const std::optional<uint64_t> since = step_.Since();
    at_.v.stepLead = at_.steppedAt ? static_cast<int>(frames_ - since.value_or(at_.stepBegan)) : -1;
    at_.v.defender = d;
}

Reason Judge::Why() const {
    return Decide({.isThrow = at_.startA.attack == Attack::Throw,
                   .homing = at_.homing,
                   .contact = at_.contact,
                   .stepping = at_.steppedAt != 0,
                   .distance = at_.active ? at_.v.distance : 0},  // not known before the first active frame
                  rules_);
}

void Judge::Stepped(const Fighter& a, const Fighter& d) {
    if (d.step == Step::None || at_.steppedAt) return;
    at_.steppedAt = frames_;
    at_.steppedFrom = a.moveFrame;
    at_.stepBegan = step_.Since().value_or(frames_);  // fed just before: the step's start, maybe before the move's
}

void Judge::Anticipate(const Fighter& a, const Fighter& d, bool before) {
    Anticipation& x = at_.ahead;
    x = Anticipation{.move = at_.move, .activeStart = at_.v.activeStart, .activeEnd = at_.v.activeEnd};
    x.moveFrame = a.moveFrame;
    x.ahead = x.activeStart > a.moveFrame ? x.activeStart - a.moveFrame : 0;
    x.earliest = x.ahead < rules_.ahead;
    x.angleAtStart = at_.v.angleAtStart;
    x.angleNow = Aim(a, d).second;
    // How A and D went over the frame fed before, in A's move frames (one, or more over a hitch), within the move: the
    // frame before its start is another move's, from which A turns at once toward D.
    float k = 0;
    if (before && lastA_.move == a.move && a.moveFrame > lastA_.moveFrame)
        k = static_cast<float>(x.ahead) / static_cast<float>(a.moveFrame - lastA_.moveFrame);
    std::tie(x.distance, x.angle) = Aim(Onward(lastA_, a, k), Onward(lastD_, d, k));
    x.stepping = d.step != Step::None;
    x.steppedFrom = at_.steppedFrom;
    if (at_.steppedAt) x.stepLead = static_cast<int>(frames_ + x.ahead - at_.stepBegan);
    x.reason = Decide({.isThrow = at_.startA.attack == Attack::Throw,
                       .homing = at_.homing,
                       .stepping = at_.steppedAt != 0,
                       .distance = x.distance,
                       .line = true,
                       .angleAtStart = x.angleAtStart,
                       .angleAtActive = x.angle},
                      rules_);
    x.just = x.reason == Reason::Evaded && static_cast<uint32_t>(x.stepLead) <= rules_.justWindow;
    at_.anticipated = true;
    at_.anticipatedAt = frames_;
    anticipated_ = x;
    if (x.reason == Reason::Evaded) Show(Cue::Kind::Ahead, x.ahead);
}

void Judge::Show(Cue::Kind kind, uint32_t ahead) {
    at_.shown = true;
    at_.shownAt = frames_;
    cues_.Add({.kind = kind, .move = at_.move, .ahead = ahead});
}

void Judge::Unshow(Cue::Kind kind, Reason why) {
    if (!at_.shown) return;
    at_.shown = false;
    if (at_.shownAt == frames_ && cues_.Drop(at_.move)) return;  // shown at this very frame: as if never
    cues_.Add({.kind = kind, .move = at_.move, .why = why});
}

std::optional<Verdict> Judge::Close() {
    Verdict v = at_.v;
    v.reason = Why();
    v.just = v.reason == Reason::Evaded && static_cast<uint32_t>(v.stepLead) <= rules_.justWindow;
    v.waited = static_cast<uint32_t>(frames_ - at_.activatedAt);
    v.contact = at_.contact;
    if (at_.anticipated) v.anticipated = at_.ahead;
    if (v.reason != Reason::Evaded)
        Unshow(Cue::Kind::Refused, v.reason);  // (a contact took it back as soon as it showed)
    else if (!at_.shown)
        Show(Cue::Kind::Verdict, 0);  // the anticipated verdict did not show it: no evade without its afterimage
    at_.decided = true;
    given_ = v;
    givenAt_ = frames_;
    return v;
}

void Judge::Touch(const Fighter& d) {
    if (d.contact != at_.contact && (d.contact == Contact::Hit || at_.contact == Contact::None)) {
        at_.contact = d.contact;
        at_.contactAt = frames_;
        Unshow(Cue::Kind::Refused, d.contact == Contact::Hit ? Reason::Hit : Reason::Blocked);
    }
}

std::optional<Verdict> Judge::Feed(const Fighter& a, const Fighter& d) {
    ++frames_;
    step_.Feed(d.step, frames_);
    anticipated_.reset();
    unanswered_.reset();
    cues_.Clear();
    std::optional<Verdict> out = Advance(a, d, lastAt_ && lastAt_ + 1 == frames_);
    lastA_ = a;
    lastD_ = d;
    lastAt_ = frames_;
    return out;
}

std::optional<Verdict> Judge::Advance(const Fighter& a, const Fighter& d, bool before) {
    std::optional<Verdict> out;
    if (at_.on && (a.move != at_.move || a.moveFrame < at_.lastFrame)) {  // A's move changed, or started again
        if (at_.active && !at_.decided) {  // ended inside its window, or on the frame after: decided now
            // D shows a contact a frame late: what it shows now is the ended move's, A's new one is at its start
            // (in Practice the 2nd hit of a string came out on the very frame its 1st one's hit showed).
            Touch(d);
            out = Close();
        } else if (!at_.active && at_.anticipated) {
            unanswered_ = at_.ahead;  // ended before its first active frame: no verdict to carry it
            Unshow(Cue::Kind::Ended, Reason::Evaded);
        }
        prior_ = {.on = at_.shown, .at = at_.shownAt, .move = at_.move};  // stands, unless a rollback undoes it
        at_ = Attempt{};                                                  // ended before it: nothing to say
    }
    // An attack from its start-up, or at the latest its first active frame: what comes later has no start to judge by.
    if (!at_.on && IsAttack(a) && a.moveFrame <= a.activeStart) Open(a, d);
    if (!at_.on) return out;
    at_.lastFrame = a.moveFrame;
    if (at_.decided) return out;
    if (!at_.active) {
        if (a.tracking == Tracking::Homing) at_.homing = true;  // the start-up says how it tracks
        Stepped(a, d);                                          // C4, up to the first active frame
        if (!at_.anticipated && rules_.ahead && a.moveFrame + rules_.ahead >= at_.v.activeStart)
            Anticipate(a, d, before);
        if (a.moveFrame >= at_.v.activeStart) Activate(a, d);
    }
    if (!at_.active) return out;
    Touch(d);
    if (a.moveFrame > at_.v.activeEnd) out = Close();  // the window is over (what D shows now counts too)
    return out;
}

std::optional<Verdict> Judge::Rewind(uint32_t frames) {
    const uint64_t to = frames_ > frames ? frames_ - frames : 0;  // the last frame kept
    frames_ = to;
    step_.Rewind(to);
    lastAt_ = 0;  // the frame before the replay's first is not kept
    std::optional<Verdict> withdrawn;
    if (given_ && givenAt_ > to) withdrawn = std::exchange(given_, std::nullopt);
    // An afterimage shown in the frames undone is taken back: the replay shows it again if it evades again.
    cues_.Clear();
    if (prior_.on && prior_.at > to) {
        prior_.on = false;
        cues_.Add({.kind = Cue::Kind::Withdrawn, .move = prior_.move});
    }
    if (at_.on && at_.shown && at_.shownAt > to) {
        at_.shown = false;
        cues_.Add({.kind = Cue::Kind::Withdrawn, .move = at_.move});
    }
    if (!at_.on) return withdrawn;
    if (at_.openedAt > to) {  // the move started in the frames undone
        at_ = Attempt{};
        return withdrawn;
    }
    if (withdrawn) at_.decided = false;  // its own: the move before is decided at the latest when this one starts
    if (at_.active && at_.activatedAt > to) at_.active = false;
    if (at_.anticipated && at_.anticipatedAt > to) at_.anticipated = false;  // the replay gives it again
    if (at_.steppedAt > to) at_.steppedAt = at_.stepBegan = at_.steppedFrom = 0;
    if (at_.contactAt > to) {
        at_.contact = Contact::None;
        at_.contactAt = 0;
    }
    at_.lastFrame = 0;  // the replayed frames of the move are not a new start
    return withdrawn;
}

}  // namespace zanzo::evade
