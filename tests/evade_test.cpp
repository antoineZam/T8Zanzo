// Checks the evade rule on made-up frame sequences, one per case of the design: an evade (just or not), a hit, a
// block, no step, too far, a homing move, a throw, a move cut before its first active frame, the cases measured in
// Practice that set the thresholds (a jab turning toward D during its start-up, the 2nd hit of a string after an
// evade, the range), the line judged by the anticipated verdict only (off the axis from the start, still on it at the
// first active frame: evades of the verdict since 2026-12-18), its C4 (a step at the move's start or during its
// start-up, over or not by the first active frame; begun at it; begun later; over before the move; two steps), a
// chain, the hit of a move shown as the next one starts, frames skipped,
// a move first seen past its window, a tracking move with the facing known, moves that are not attacks, rollbacks (a
// replay gives the same verdict; a verdict given in the frames undone is withdrawn and given back, also once its move
// is over; a move's end played again gives none), when an evade may still come (what D's afterimage waits for), the
// anticipated verdict (given once, 2 frames ahead, where both will be extrapolated; its C4, a step at the move's start
// or since, over or not; short start-ups and a hitch; A turning through 180 degrees; a contact after it; C1, C5, C6; a
// move cut after it; rollbacks), what the attacks do to D's afterimage (shown at the anticipated EVADE, kept at the
// verdict's; taken away as soon as the attack touches, when the verdict refuses it, when the attack ends before its
// first active frame; shown at the verdict when the anticipated verdict did not, or with none; nothing for a reveal
// taken back at its own frame; rollbacks of the current attack's and of the last one's), the player data's values and
// their names, when a step begins on the states seen in
// game, the distance and the angle off A's facing. No Windows: runs on Linux too.
#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "../src/evade.h"
#include "testing.h"

using namespace zanzo;
using evade::Contact;
using evade::Fighter;
using evade::Reason;
using evade::Step;
using testing::Check;

namespace {

// The scenes below were written for the anticipated verdict 2 frames before the first active frame; the rule's default
// is 5 (the user's choice of 2026-12-19), so each judge says 2 explicitly.
evade::Rules Ahead2() {
    evade::Rules rules;
    rules.ahead = 2;
    return rules;
}

// A at the origin facing +x throws move 1452, active on its frames 12 to 14, a linear mid; D stands 100 away on the
// axis. A sequence is 20 frames of that move, then A goes back to standing (move 32769, not an attack).
struct Scene {
    Fighter a, d;
    Scene() {
        a.move = 1452;
        a.activeStart = 12;
        a.activeEnd = 14;
        a.attack = evade::Attack::Mid;
        a.tracking = evade::Tracking::Linear;
        d.x = 100;
        d.move = 32769;
    }
};

// What D does at the frame of A's move `f`: the caller's lambda changes it.
template <class Shape>
std::vector<evade::Verdict> Play(evade::Judge& judge, Scene scene, Shape shape, uint32_t frames = 20) {
    std::vector<evade::Verdict> out;
    for (uint32_t f = 1; f <= frames; ++f) {
        Fighter a = scene.a, d = scene.d;
        a.moveFrame = f;
        shape(f, a, d);
        if (auto v = judge.Feed(a, d)) out.push_back(*v);
    }
    Fighter standing;  // back to neutral: not an attack
    standing.move = 32769;
    standing.moveFrame = 1;
    if (auto v = judge.Feed(standing, scene.d)) out.push_back(*v);
    return out;
}

// D sidesteps from frame `from` of A's move, drifting 12 a frame off the axis.
auto Sidestep(uint32_t from) {
    return [from](uint32_t f, Fighter&, Fighter& d) {
        if (f < from) return;
        d.step = Step::Sidestep;
        d.y = 12.0F * static_cast<float>(f - from + 1);
    };
}

// What the judge said frame by frame, anticipated verdicts included: the frames they were given at, those left
// without a verdict, the verdicts.
struct Told {
    std::vector<evade::Anticipation> ahead, unanswered;
    std::vector<uint32_t> at;  // A's move frame of each anticipated verdict given
    std::vector<evade::Verdict> verdicts;
    void Feed(evade::Judge& j, const Fighter& a, const Fighter& d) {
        if (auto v = j.Feed(a, d)) verdicts.push_back(*v);
        if (const std::optional<evade::Anticipation>& x = j.Anticipated())
            ahead.push_back(*x), at.push_back(a.moveFrame);
        if (const std::optional<evade::Anticipation>& x = j.Unanswered()) unanswered.push_back(*x);
    }
    // The first of each, or nothing (a test that fails must not read past them).
    evade::Anticipation First() const { return ahead.empty() ? evade::Anticipation{} : ahead[0]; }
    evade::Anticipation FirstUnanswered() const { return unanswered.empty() ? evade::Anticipation{} : unanswered[0]; }
    const evade::Verdict* FirstVerdict() const { return verdicts.empty() ? nullptr : verdicts.data(); }
};
template <class Shape>
Told PlayAll(evade::Judge& judge, Scene scene, Shape shape, uint32_t frames = 20) {
    Told out;
    for (uint32_t f = 1; f <= frames; ++f) {
        Fighter a = scene.a, d = scene.d;
        a.moveFrame = f;
        shape(f, a, d);
        out.Feed(judge, a, d);
    }
    Fighter standing;
    standing.move = 32769;
    standing.moveFrame = 1;
    out.Feed(judge, standing, scene.d);
    return out;
}

// The cues the judge gave for D's afterimage at each frame: " ahead@10 refused@12(hit)" (A's move frame, "end" for the
// frame A stands again after the move).
std::string CuesAt(const evade::Judge& j, const std::string& at) {
    std::string out;
    for (const evade::Cue& c : j.Cued()) {
        out += " " + std::string(evade::Name(c.kind)) + "@" + at;
        if (c.kind == evade::Cue::Kind::Refused) out += "(" + std::string(evade::Name(c.why)) + ")";
    }
    return out;
}
template <class Shape>
std::string CuesOf(evade::Judge& judge, Scene scene, Shape shape, uint32_t frames = 20) {
    std::string out;
    for (uint32_t f = 1; f <= frames; ++f) {
        Fighter a = scene.a, d = scene.d;
        a.moveFrame = f;
        shape(f, a, d);
        judge.Feed(a, d);
        out += CuesAt(judge, std::to_string(f));
    }
    judge.Feed(Fighter{.move = 32769, .moveFrame = 1}, scene.d);
    return out + CuesAt(judge, "end");
}

bool One(const std::vector<evade::Verdict>& v, Reason r) { return v.size() == 1 && v[0].reason == r; }
std::string Said(const std::vector<evade::Verdict>& v) {
    std::string out;
    for (const evade::Verdict& x : v) out += " | " + evade::Describe(x, "P2", "P1");
    return out.empty() ? " | nothing" : out;
}

int Run() {
    const Scene scene;
    {
        evade::Judge j(Ahead2());
        auto v = Play(j, scene, Sidestep(8));  // step 4 frames before the first active frame
        Check(One(v, Reason::Evaded) && v[0].just && v[0].stepLead == 4 && v[0].activeStart == 12 &&
                  v[0].distance > 100 && v[0].angleAtActive > 25,
              "a late sidestep: a just evade" + Said(v));
        Check(!v.empty() && v[0].waited == 3,
              "given 3 frames after the first active frame (12): the window's 13 and 14, then 15, the first frame "
              "past it");
        const std::string line = v.empty() ? "" : evade::Describe(v[0], "P2", "P1");
        Check(line ==
                  "EVADE P2 vs P1 move 1452 active 12-14: distance 117, angle 0.0 -> 31.0, step 4 frames before -> "
                  "JUST | P1 in move 32769: sidestep, simple 0",
              "the log line says it, and what D was doing at the first active frame: " + line);
        // What D was doing, as the log shows it: the two cases the rule leaves open (seen in game on 2026-12-16), an
        // attack that starts by stepping aside (Reina's 1630, a mid) and a side roll on the ground (simple state 20).
        evade::Verdict x = v.empty() ? evade::Verdict{} : v[0];
        x.defender.move = 1630;
        x.defender.attack = evade::Attack::Mid;
        x.defender.simpleState = 1;
        Check(evade::Describe(x, "P2", "P1").ends_with("| P1 in move 1630: sidestep, simple 1, attack mid"),
              "D attacking while it steps aside: " + evade::Describe(x, "P2", "P1"));
        x.defender.move = 440;
        x.defender.attack = evade::Attack::None;
        x.defender.simpleState = 20;
        Check(evade::Describe(x, "P2", "P1").ends_with("| P1 in move 440: sidestep, simple 20"),
              "D rolling aside on the ground: " + evade::Describe(x, "P2", "P1"));
        x.reason = Reason::NotStepping;
        x.stepLead = -1;
        x.defender = Fighter{.move = 32769, .simpleState = 3};
        Check(evade::Describe(x, "P1", "P2").ends_with("no step -> not_stepping | P2 in move 32769: simple 3"),
              "D standing: " + evade::Describe(x, "P1", "P2"));
    }
    {
        // D steps from A's frame 1, slowly at first: 60 off the axis at the first active frame
        evade::Judge j(Ahead2());
        auto v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            d.step = Step::Sidestep;
            d.y = 5.0F * static_cast<float>(f);
        });
        Check(One(v, Reason::Evaded) && !v[0].just && v[0].stepLead == 11,
              "an early sidestep: an evade, not just" + Said(v));
    }
    {
        evade::Judge j(Ahead2());
        auto v = Play(j, scene, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f >= 12) d.contact = Contact::Hit;
        });
        Check(One(v, Reason::Hit), "touched while stepping: hit" + Said(v));
    }
    {
        evade::Judge j(Ahead2());
        auto v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f >= 13) d.contact = Contact::Blocked;
        });
        Check(One(v, Reason::Blocked), "blocked: no evade" + Said(v));
    }
    {
        evade::Judge j(Ahead2());
        auto v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f == 15) d.contact = Contact::Hit;  // the outcome shows on the frame after the window
        });
        Check(One(v, Reason::Hit), "a contact seen on the deciding frame counts" + Said(v));
    }
    {
        evade::Judge j(Ahead2());
        auto v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f >= 8) d.y = 6.0F * static_cast<float>(f - 7);  // off the axis, but walking, not a sidestep
        });
        Check(One(v, Reason::NotStepping), "off the axis without a sidestep: not stepping" + Said(v));
    }
    {
        evade::Judge j(Ahead2());
        Scene far = scene;
        far.d.x = 120;  // 134 away at the first active frame: Reina's jab hit up to 110 cm, was blocked at 122
        auto v = Play(j, far, Sidestep(8));
        Check(One(v, Reason::OutOfRange) && v[0].distance > 130,
              "farther than 130 cm at the first active frame: out of range" + Said(v));
        evade::Rules any = Ahead2();
        any.maxDistance = 0;
        evade::Judge k(any);
        v = Play(k, far, Sidestep(8));
        Check(One(v, Reason::Evaded), "evade_max_distance 0: any distance" + Said(v));
    }
    {
        evade::Judge j(Ahead2());
        Scene side = scene;
        side.d.y = 80;  // 39 degrees off when the move starts
        Fighter& a = side.a;
        a.facingKnown = true;  // A faces +x: D is off its axis from the start
        const Told s = PlayAll(j, side, Sidestep(8));
        Check(One(s.verdicts, Reason::Evaded) && s.verdicts[0].angleAtStart > 30 && s.ahead.size() == 1 &&
                  s.ahead[0].reason == Reason::NotInLine,
              "off the axis from the start, whiffed on a step: an evade; not in line for the anticipated verdict" +
                  Said(s.verdicts));
    }
    {
        // Measured in Practice on 2026-12-16: a jab turns toward D during its start-up, so it may start well off D (up
        // to 25 degrees for jabs that hit). A starts facing +x with D 80 cm away 25 degrees off, turns 2.5 degrees a
        // frame toward D, and D steps away from frame 6: an evade (the placeholder of 15 degrees missed it).
        Scene turn = scene;
        turn.a.facingKnown = true;
        const double off = 25 * std::numbers::pi / 180;
        const auto at = [off](double along, double aside) {
            return std::pair{static_cast<float>(along * std::cos(off) - aside * std::sin(off)),
                             static_cast<float>(along * std::sin(off) + aside * std::cos(off))};
        };
        auto shape = [&](uint32_t f, Fighter& a, Fighter& d) {
            a.yaw = std::min(25.0F, 2.5F * static_cast<float>(f - 1));
            const double aside = f >= 6 ? 6.0 * (f - 5) : 0;
            if (f >= 6) d.step = Step::Sidestep;
            std::tie(d.x, d.y) = at(80, aside);
        };
        evade::Judge j(Ahead2());
        auto v = Play(j, turn, shape);
        Check(One(v, Reason::Evaded) && std::fabs(v[0].angleAtStart - 25) < 0.1F && v[0].angleAtActive > 25,
              "a jab that starts 25 degrees off D and turns toward it, sidestepped: an evade" + Said(v));
        evade::Rules placeholder = Ahead2();
        placeholder.startAngle = 15;
        evade::Judge k(placeholder);
        const Told s = PlayAll(k, turn, shape);
        Check(One(s.verdicts, Reason::Evaded) && s.ahead.size() == 1 && s.ahead[0].reason == Reason::NotInLine,
              "with the placeholder of 15 degrees: not in line for the anticipated verdict, the verdict an evade" +
                  Said(s.verdicts));
    }
    {
        // The 2nd hit of a string after an evade: D is where the 1st hit's step took it, 42.8 degrees off A's facing
        // when the move starts (seen in game), and still stepping. It whiffs: an evade too (the user's choice of
        // 2026-12-18: a step going on when the attack starts is enough; its echo, shown for the 1st hit, stays as it
        // is); the anticipated verdict leaves it to the verdict (not in line).
        Scene second = scene;
        second.a.facingKnown = true;
        second.d.x = 71 * std::cos(42.8F * std::numbers::pi_v<float> / 180);
        second.d.y = 71 * std::sin(42.8F * std::numbers::pi_v<float> / 180);
        second.d.step = Step::Sidewalk;
        evade::Judge j(Ahead2());
        const Told s =
            PlayAll(j, second, [](uint32_t f, Fighter&, Fighter& d) { d.y += 4.0F * static_cast<float>(f - 1); });
        Check(One(s.verdicts, Reason::Evaded) && std::fabs(s.verdicts[0].angleAtStart - 42.8F) < 0.1F &&
                  s.ahead.size() == 1 && s.ahead[0].reason == Reason::NotInLine,
              "the 2nd hit of a string, D already 42.8 degrees off when it starts: an evade; not in line ahead" +
                  Said(s.verdicts));
    }
    {
        // A late step (seen on 2026-12-18: 4 to 7 frames before the first active frame, 9 to 23 degrees off then, the
        // attack whiffed): an evade of the verdict; still in line for the anticipated verdict.
        evade::Judge j(Ahead2());
        const Told s = PlayAll(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f >= 10) d.step = Step::Sidestep, d.y = 2;  // a sidestep that barely moves
        });
        Check(One(s.verdicts, Reason::Evaded) && s.verdicts[0].angleAtActive < 25 && s.ahead.size() == 1 &&
                  s.ahead[0].reason == Reason::StillInLine,
              "a sidestep still on the axis, whiffed: an evade; still in line ahead" + Said(s.verdicts));
    }
    {
        // The verdict's C4 (the user's rule of 2026-12-18): D stepping at the move's start or at any frame of its
        // start-up up to the first active frame (12), its step over by then or not.
        auto stepping = [](uint32_t from, uint32_t to) {  // D steps on A's frames from..to, 12 cm a frame aside
            return [from, to](uint32_t f, Fighter&, Fighter& d) {
                if (f >= from) d.y = 12.0F * static_cast<float>(std::min(f, to) - from + 1);
                if (f >= from && f <= to) d.step = Step::Sidestep;
            };
        };
        evade::Judge j(Ahead2());
        auto v = Play(j, scene, stepping(3, 8));  // over at frame 8, D standing aside from 9
        Check(One(v, Reason::Evaded) && v[0].stepLead == 9 && !v[0].just && v[0].defender.step == Step::None,
              "a step over before the first active frame: an evade, its lead from its own start (frame 3)" + Said(v));
        const std::string line = v.empty() ? "" : evade::Describe(v[0], "P2", "P1");
        Check(line.ends_with("step 9 frames before -> evaded | P1 in move 32769: simple 0"),
              "the line: the step that counted, D no longer stepping at the first active frame: " + line);
        v = Play(j, scene, stepping(12, 20));
        Check(One(v, Reason::Evaded) && v[0].stepLead == 0 && v[0].just,
              "a step begun at the first active frame: JUST" + Said(v));
        v = Play(j, scene, stepping(13, 20));
        Check(One(v, Reason::NotStepping) && v[0].stepLead == -1,
              "a step begun after the first active frame: not stepping" + Said(v));
        v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) {  // a step at the move's start, another from 9
            if (f <= 4 || f >= 9) d.step = Step::Sidestep;
            d.y = 5.0F * static_cast<float>(f);
        });
        Check(One(v, Reason::Evaded) && v[0].stepLead == 3 && v[0].just,
              "two steps: the lead of the one going on at the first active frame (from 9)" + Said(v));
        for (uint32_t f = 1; f <= 6; ++f) {  // a step over before A's move starts
            Fighter d = scene.d;
            d.step = Step::Sidestep;
            j.Feed(Fighter{.move = 32769, .moveFrame = f}, d);
        }
        v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) { d.y = 6.0F * static_cast<float>(f + 6); });
        Check(One(v, Reason::NotStepping), "a step over before the move started: not stepping" + Said(v));
    }
    {
        evade::Judge j(Ahead2());
        Scene homing = scene;
        homing.a.tracking = evade::Tracking::Homing;
        auto v = Play(j, homing, Sidestep(8));
        Check(One(v, Reason::Homing), "a homing move never counts" + Said(v));
        Scene late = scene;
        late.a.tracking = evade::Tracking::Unknown;  // the state says homing only from frame 4 of the start-up
        v = Play(j, late, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f >= 4 && f < 12) a.tracking = evade::Tracking::Homing;
        });
        Check(One(v, Reason::Homing), "homing seen during the start-up only: still homing" + Said(v));
        Scene grab = scene;
        grab.a.attack = evade::Attack::Throw;
        v = Play(j, grab, Sidestep(8));
        Check(One(v, Reason::Throw), "a throw never counts" + Said(v));
    }
    {
        evade::Judge j(Ahead2());
        auto v = Play(j, scene, Sidestep(8), 9);  // A's move cut at its frame 9 (back to neutral)
        Check(v.empty(), "a move cut before its first active frame: nothing" + Said(v));
        Scene walk = scene;
        walk.a.attack = evade::Attack::None;
        walk.a.activeStart = walk.a.activeEnd = 0;
        v = Play(j, walk, Sidestep(8));
        Check(v.empty(), "a move that is not an attack: nothing" + Said(v));
    }
    {
        evade::Judge j(Ahead2());  // a chain: 1452 evaded, then 1453 hits
        auto v = Play(j, scene, Sidestep(8), 16);
        Scene second = scene;
        second.a.move = 1453;
        second.a.activeStart = 9;
        second.a.activeEnd = 10;
        auto w = Play(j, second, [](uint32_t f, Fighter&, Fighter& d) {
            if (f >= 9) d.contact = Contact::Hit;
        });
        Check(One(v, Reason::Evaded) && One(w, Reason::Hit) && w[0].move == 1453,
              "a chain is judged move by move" + Said(v) + Said(w));
    }
    {
        evade::Judge j(Ahead2());  // the move leaves its window for another move: decided then
        std::vector<evade::Verdict> v;
        for (uint32_t f = 1; f <= 13; ++f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            Sidestep(8)(f, a, d);
            if (auto x = j.Feed(a, d)) v.push_back(*x);
        }
        Fighter next = scene.a;
        next.move = 1460;
        next.moveFrame = 1;
        if (auto x = j.Feed(next, scene.d)) v.push_back(*x);
        Check(One(v, Reason::Evaded) && v[0].move == 1452 && v[0].waited == 2,
              "a move cut inside its window is decided when it ends, 2 frames after its first active one" + Said(v));
    }
    {
        // seen in Practice: the 2nd hit of a string comes out on the frame the 1st one's hit shows
        evade::Judge j(Ahead2());
        std::vector<evade::Verdict> v;
        for (uint32_t f = 1; f <= 14; ++f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            Sidestep(8)(f, a, d);  // 31 off the axis at the first active frame: an evade, but for the hit
            if (auto x = j.Feed(a, d)) v.push_back(*x);
        }
        Fighter next = scene.a, d = scene.d;
        next.move = 1453;
        next.moveFrame = 1;
        Sidestep(8)(15, next, d);
        d.contact = Contact::Hit;
        if (auto x = j.Feed(next, d)) v.push_back(*x);
        Check(One(v, Reason::Hit) && v[0].move == 1452,
              "a hit shown as the next move starts is the ended move's: hit, not an evade" + Said(v));
    }
    {
        // frames 11 and 12 never seen (a hitch): the first active frame is the first seen after
        evade::Judge j(Ahead2());
        std::vector<evade::Verdict> v;
        for (uint32_t f : {1U, 5U, 8U, 9U, 10U, 13U, 14U, 15U}) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            Sidestep(8)(f, a, d);
            if (auto x = j.Feed(a, d)) v.push_back(*x);
        }
        Check(One(v, Reason::Evaded), "skipped frames: still judged" + Said(v));
    }
    {
        // A turns to follow D (a tracking move): with its facing known, D stays in line. Here it whiffs all the same:
        // an evade of the verdict (a move that turns with D mostly touches it: C3 tells); still in line ahead.
        evade::Judge j(Ahead2());
        Scene track = scene;
        track.a.facingKnown = true;
        const Told s = PlayAll(j, track, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            a.yaw = static_cast<float>(std::atan2(d.y, d.x) * 180.0 / 3.14159265358979);
        });
        Check(One(s.verdicts, Reason::Evaded) && s.ahead.size() == 1 && s.ahead[0].reason == Reason::StillInLine,
              "a move that turns with D, whiffed: an evade; still in line ahead" + Said(s.verdicts));
    }
    {
        // Rollback: frames 9 to 16 undone and replayed the same way: the same single verdict, withdrawn once.
        evade::Judge j(Ahead2());
        std::vector<evade::Verdict> v;
        std::optional<evade::Verdict> withdrawn;
        auto feed = [&](uint32_t f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            Sidestep(8)(f, a, d);
            if (auto x = j.Feed(a, d)) v.push_back(*x);
        };
        for (uint32_t f = 1; f <= 16; ++f) feed(f);
        withdrawn = j.Rewind(8);
        for (uint32_t f = 9; f <= 20; ++f) feed(f);
        Check(v.size() == 2 && withdrawn && withdrawn->reason == Reason::Evaded && withdrawn->just &&
                  withdrawn->move == 1452 && v[1].reason == Reason::Evaded && v[1].just && v[1].stepLead == 4,
              "a rollback past the verdict withdraws it, gives it back, the replay gives it again" + Said(v));

        evade::Judge k(Ahead2());  // rolled back before the move started: it starts again from its first frame
        v.clear();
        for (uint32_t f = 1; f <= 6; ++f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            if (auto x = k.Feed(a, d)) v.push_back(*x);
        }
        withdrawn = k.Rewind(10);
        auto w = Play(k, scene, Sidestep(8));
        Check(v.empty() && !withdrawn && One(w, Reason::Evaded) && w[0].just, "a rollback before the move" + Said(w));

        evade::Judge m(Ahead2());  // a hit undone by the rollback, not there in the replay: an evade
        v.clear();
        for (uint32_t f = 1; f <= 13; ++f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            Sidestep(8)(f, a, d);
            if (f == 13) d.contact = Contact::Hit;  // a prediction the real inputs undo
            if (auto x = m.Feed(a, d)) v.push_back(*x);
        }
        withdrawn = m.Rewind(1);
        for (uint32_t f = 13; f <= 16; ++f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            Sidestep(8)(f, a, d);
            if (auto x = m.Feed(a, d)) v.push_back(*x);
        }
        Check(!withdrawn && One(v, Reason::Evaded), "a contact in the frames undone is forgotten" + Said(v));

        // a hit, then a rollback to before the move: the hit is given back, the replay is an evade
        evade::Judge n(Ahead2());
        auto hit = Play(n, scene, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f >= 12) d.contact = Contact::Hit;
        });
        withdrawn = n.Rewind(25);
        w = Play(n, scene, Sidestep(8));
        Check(One(hit, Reason::Hit) && withdrawn && withdrawn->reason == Reason::Hit && One(w, Reason::Evaded),
              "a rollback to before a move decided gives its verdict back" + Said(hit) + Said(w));

        // a rollback across the end of a move decided before it: its end played again, no 2nd verdict
        evade::Judge q(Ahead2());
        v = Play(q, scene, Sidestep(8));  // decided at frame 15, the next move at frame 21
        withdrawn = q.Rewind(2);
        for (uint32_t f : {20U, 21U}) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            if (f == 21) a = Fighter{.move = 32769, .moveFrame = 1};
            Sidestep(8)(f, a, d);
            if (auto x = q.Feed(a, d)) v.push_back(*x);
        }
        Check(!withdrawn && One(v, Reason::Evaded),
              "the end of a move decided before the rollback, played again: no 2nd verdict" + Said(v));
    }
    {
        // Whether an evade may still come (D's afterimage waits for it): from D's first frame of a step during the
        // start-up (8) to the verdict (15), also once D's step is over (seen in Practice: D jabbed out of it on the
        // deciding frame), or over before the first active frame; from no frame on after a contact, nor with D not
        // stepping, nor for a throw, a homing move or D out of range at the first active frame; not after a rollback
        // before D's step.
        auto pendingIn = [](evade::Judge& j, const Scene& from, auto shape, uint32_t frames) {
            std::string at;
            for (uint32_t f = 1; f <= frames; ++f) {
                Fighter a = from.a, d = from.d;
                a.moveFrame = f;
                shape(f, a, d);
                const std::optional<evade::Verdict> v = j.Feed(a, d);
                if (j.Pending()) at += " " + std::to_string(f);
                if (v) at += std::string(" -> ") + evade::Name(v->reason);
            }
            return at;
        };
        auto pending = [&](evade::Judge& j, auto shape, uint32_t frames) { return pendingIn(j, scene, shape, frames); };
        evade::Judge j(Ahead2()), k(Ahead2()), l(Ahead2()), m(Ahead2()), n(Ahead2()), o(Ahead2()), p(Ahead2()),
            q(Ahead2()), r(Ahead2());
        const std::string evaded = pending(j, Sidestep(8), 16);
        const std::string left = pending(
            k,
            [](uint32_t f, Fighter& a, Fighter& d) {
                Sidestep(8)(f, a, d);
                if (f >= 13) d.step = Step::None;  // D's step over after the first active frame
            },
            16);
        const std::string hit = pending(
            l,
            [](uint32_t f, Fighter& a, Fighter& d) {
                Sidestep(8)(f, a, d);
                if (f >= 13) d.contact = Contact::Hit;
            },
            16);
        const std::string standing = pending(m, [](uint32_t, Fighter&, Fighter&) {}, 16);
        const std::string over = pending(
            o,
            [](uint32_t f, Fighter&, Fighter& d) {
                if (f >= 3 && f <= 6) d.step = Step::Sidestep, d.y = 20;
            },
            16);
        Check(evaded == " 8 9 10 11 12 13 14 -> evaded" && left == evaded && hit == " 8 9 10 11 12 -> hit" &&
                  standing == " -> not_stepping" && over == " 3 4 5 6 7 8 9 10 11 12 13 14 -> evaded",
              "an evade may still come from D's step in the start-up to the verdict, D's step over or not; not after "
              "a contact, nor with D not stepping:" +
                  evaded + " |" + left + " |" + hit + " |" + standing + " |" + over);
        Scene grab = scene, homing = scene, far = scene;
        grab.a.attack = evade::Attack::Throw;
        homing.a.tracking = evade::Tracking::Unknown;
        far.d.x = 120;  // 134 cm away at the first active frame
        const std::string thrown = pendingIn(p, grab, Sidestep(8), 16), distant = pendingIn(r, far, Sidestep(8), 16);
        const std::string homed = pendingIn(
            q, homing,
            [](uint32_t f, Fighter& a, Fighter& d) {
                Sidestep(8)(f, a, d);
                if (f >= 10 && f < 12) a.tracking = evade::Tracking::Homing;  // seen from frame 10 of the start-up
            },
            16);
        Check(thrown == " -> throw" && homed == " 8 9 -> homing" && distant == " 8 9 10 11 -> out_of_range",
              "none to wait for with a throw, from homing seen, from out of range at the first active frame:" + thrown +
                  " |" + homed + " |" + distant);
        const std::string before = pending(n, Sidestep(8), 13);
        n.Rewind(6);  // back to frame 7: D's step (from 8) is undone
        Check(before == " 8 9 10 11 12 13" && !n.Pending(), "a rollback before D's step: no evade to wait for");
    }
    {
        evade::Judge j(Ahead2());  // frames 1 to 12 never seen: the move's start is missed
        std::vector<evade::Verdict> v;
        for (uint32_t f = 13; f <= 20; ++f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            Sidestep(8)(f, a, d);
            if (auto x = j.Feed(a, d)) v.push_back(*x);
        }
        Check(v.empty(), "a move first seen past its first active frame: nothing to judge" + Said(v));
    }
    {
        // The anticipated verdict, 2 frames before the first active frame (12): given once, at move frame 10, where D
        // will be extrapolated from its frame 9 (12 a frame aside: 60 off at frame 12, 31.0 degrees, as the verdict
        // measures it then); the verdict on the move carries it.
        evade::Judge j(Ahead2());
        const Told s = PlayAll(j, scene, Sidestep(8));
        const evade::Anticipation a = s.ahead.empty() ? evade::Anticipation{} : s.ahead[0];
        Check(s.ahead.size() == 1 && s.at[0] == 10 && a.reason == Reason::Evaded && a.just && a.ahead == 2 &&
                  !a.earliest && a.stepLead == 4 && a.steppedFrom == 8 && a.stepping,
              "a late sidestep: anticipated at move frame 10, 2 frames ahead, a just evade");
        const std::string line = evade::Describe(a, "P2", "P1");
        Check(line ==
                  "ANTICIPATE P2 vs P1 move 1452 active 12-14 at move frame 10, 2 frame(s) ahead: distance 117, angle "
                  "0.0 -> 19.8 now -> 31.0, step 4 frames before (stepping from move frame 8, still) -> JUST",
              "its line: D 19.8 degrees off now, 31.0 at the first active frame: " + line);
        const evade::Verdict v = s.verdicts.empty() ? evade::Verdict{} : s.verdicts[0];
        Check(One(s.verdicts, Reason::Evaded) && v.anticipated && v.anticipated->moveFrame == 10 &&
                  std::fabs(v.anticipated->angle - v.angleAtActive) < 0.01F &&
                  std::fabs(v.anticipated->distance - v.distance) < 0.01F && v.contact == Contact::None,
              "the verdict carries it; extrapolated, the distance and the angle are the first active frame's");
        const std::string outcome = evade::Outcome(a, &v, "P2", "P1");
        Check(outcome ==
                  "ANTICIPATED P2 vs P1 move 1452 active 12-14: JUST 2 frame(s) ahead -> whiffed; the verdict: EVADE "
                  "(JUST), 5 frame(s) later",
              "what it did and what the rule said, 5 frames later (2 ahead, then 3 to the verdict): " + outcome);
        Check(s.unanswered.empty(), "a move that reached its window: no anticipated verdict left unanswered");
    }
    {
        // C4 of the anticipated verdict: a step at the move's start or at any frame from it to the decision, over or
        // not; not one over before the move began.
        evade::Judge j(Ahead2());  // D steps from frame 3 to 8, then stands 72 off the axis
        Told s = PlayAll(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f >= 3) d.y = 12.0F * static_cast<float>(std::min(f, 8U) - 2);
            if (f >= 3 && f <= 8) d.step = Step::Sidestep;
        });
        Check(s.ahead.size() == 1 && s.ahead[0].reason == Reason::Evaded && !s.ahead[0].stepping &&
                  s.ahead[0].steppedFrom == 3 && s.ahead[0].stepLead == 9 && !s.ahead[0].just &&
                  std::fabs(s.ahead[0].angle - 35.8F) < 0.1F && One(s.verdicts, Reason::Evaded) &&
                  s.verdicts[0].stepLead == 9,
              "a step over before the decision counts (D standing 35.8 degrees off then): evaded, as the verdict says" +
                  Said(s.verdicts));
        const std::string outcome = evade::Outcome(s.First(), s.FirstVerdict(), "P2", "P1");
        Check(outcome.ends_with("evaded 2 frame(s) ahead -> whiffed; the verdict: EVADE (evaded), 5 frame(s) later"),
              outcome);
        const auto before = [&](evade::Judge& k, bool through) {  // D walks aside on the 6 frames before A's move
            for (uint32_t f = 1; f <= 6; ++f) {
                Fighter standing{.move = 32769, .moveFrame = f}, d = scene.d;
                d.step = Step::Sidewalk;
                k.Feed(standing, d);
            }
            return PlayAll(k, scene, [through](uint32_t f, Fighter&, Fighter& d) {
                d.y = 6.0F * static_cast<float>(f);  // 72 off at frame 12
                if (through && f <= 4) d.step = Step::Sidewalk;
            });
        };
        evade::Judge k(Ahead2()), l(Ahead2());
        s = before(k, false);
        Check(s.ahead.size() == 1 && s.ahead[0].reason == Reason::NotStepping && s.ahead[0].stepLead == -1 &&
                  One(s.verdicts, Reason::NotStepping),
              "a step over before the move began: not stepping");
        s = before(l, true);
        Check(s.ahead.size() == 1 && s.ahead[0].reason == Reason::Evaded && s.ahead[0].steppedFrom == 1 &&
                  s.ahead[0].stepLead == 17 && !s.ahead[0].stepping && One(s.verdicts, Reason::Evaded) &&
                  s.verdicts[0].stepLead == 17,
              "a step going on when the move began: counted from its own start, 17 frames before the first active "
              "one" +
                  (s.ahead.empty() ? std::string() : " | " + evade::Describe(s.ahead[0], "P2", "P1")));
    }
    {
        // Moves with a start-up shorter than the frames ahead, or whose frames before the decision were not seen:
        // given at the first frame seen, as early as can be.
        Scene quick = scene;
        quick.a.activeStart = quick.a.activeEnd = 2;
        evade::Judge j(Ahead2()), k(Ahead2()), l(Ahead2());
        Told s = PlayAll(j, quick, Sidestep(1), 6);
        Check(s.ahead.size() == 1 && s.at[0] == 1 && s.ahead[0].ahead == 1 && s.ahead[0].earliest,
              "active from frame 2: given at frame 1, 1 frame ahead, the earliest");
        Check(evade::Describe(s.First(), "P1", "P2").find("at move frame 1, 1 frame(s) ahead (the earliest): ") !=
                  std::string::npos,
              evade::Describe(s.First(), "P1", "P2"));
        quick.a.activeStart = quick.a.activeEnd = 1;
        s = PlayAll(k, quick, Sidestep(1), 4);
        Check(s.ahead.size() == 1 && s.at[0] == 1 && s.ahead[0].ahead == 0 && s.ahead[0].earliest,
              "active from frame 1: given at it, 0 ahead");
        std::vector<uint32_t> at;
        evade::Anticipation got;
        for (uint32_t f : {1U, 5U, 8U, 11U, 12U, 13U, 14U, 15U}) {  // frames 9 and 10 not seen: a hitch
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            Sidestep(8)(f, a, d);
            j.Feed(a, d);
            if (const std::optional<evade::Anticipation>& x = j.Anticipated()) at.push_back(f), got = *x;
        }
        Check(at == std::vector<uint32_t>{11} && got.ahead == 1 && got.earliest && std::fabs(got.angle - 31.0F) < 0.1F,
              "frames 9 and 10 not seen: given at 11, 1 ahead, D's move from 8 to 11 taken a frame at a time");
        evade::Rules none;
        none.ahead = 0;
        evade::Judge m(none);
        s = PlayAll(m, scene, Sidestep(8));
        Check(s.ahead.empty() && One(s.verdicts, Reason::Evaded) && !s.verdicts[0].anticipated,
              "evade_ahead 0: no anticipated verdict");
        l.Feed(Fighter{.move = 32769, .moveFrame = 1}, scene.d);
        Check(!l.Anticipated() && !l.Unanswered(), "no attack: nothing");
    }
    {
        // Extrapolated: A turning 1.5 degrees a frame through 180 (178 at frame 8, -177.5 at frame 11), D still 100 cm
        // behind its start axis, frames 9 and 10 not seen (a hitch): A's turn from 8 to 11 is 4.5 degrees, not -355.5,
        // shared out a frame at a time: 4 degrees off at the first active frame, as the verdict measures it. (Without a
        // hitch the frames ahead are a whole number of frames before: a turn taken the long way round would only add
        // whole turns.)
        Scene turn = scene;
        turn.a.facingKnown = true;
        turn.d.x = -100;
        evade::Judge j(Ahead2());
        Told s;
        for (uint32_t f : {1U, 2U, 5U, 8U, 11U, 12U, 13U, 14U, 15U, 16U}) {
            Fighter a = turn.a, d = turn.d;
            a.moveFrame = f;
            a.yaw = std::remainder(179.5F + 1.5F * (static_cast<float>(f) - 9), 360.0F);
            s.Feed(j, a, d);
        }
        Check(s.ahead.size() == 1 && s.at[0] == 11 && One(s.verdicts, Reason::NotStepping) &&
                  std::fabs(s.ahead[0].angle - 4.0F) < 0.05F &&
                  std::fabs(s.ahead[0].angle - s.verdicts[0].angleAtActive) < 0.05F &&
                  std::fabs(s.ahead[0].angleNow - 2.5F) < 0.05F,
              "A's turn taken the short way round: 2.5 degrees off now, 4 at the first active frame | " +
                  evade::Describe(s.First(), "P2", "P1"));
    }
    {
        // What the anticipated verdict cannot know: a contact still to come; and what it can, C1, C5, C6.
        evade::Judge j(Ahead2());
        Told s = PlayAll(j, scene, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f >= 12) d.contact = Contact::Hit;
        });
        Check(s.ahead.size() == 1 && s.ahead[0].reason == Reason::Evaded && One(s.verdicts, Reason::Hit) &&
                  s.verdicts[0].contact == Contact::Hit,
              "anticipated an evade, then the attack hits: the verdict says so");
        Check(evade::Outcome(s.First(), s.FirstVerdict(), "P2", "P1")
                  .ends_with("JUST 2 frame(s) ahead -> hit; the verdict: NO_EVADE (hit), 5 frame(s) later"),
              evade::Outcome(s.First(), s.FirstVerdict(), "P2", "P1"));
        s = PlayAll(j, scene, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f >= 12) d.contact = Contact::Blocked;
        });
        Check(One(s.verdicts, Reason::Blocked) && s.verdicts[0].contact == Contact::Blocked &&
                  evade::Outcome(s.First(), s.FirstVerdict(), "P2", "P1").find("-> blocked; ") != std::string::npos,
              "blocked after it");
        Scene homing = scene;
        homing.a.tracking = evade::Tracking::Unknown;
        s = PlayAll(j, homing, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f == 4) a.tracking = evade::Tracking::Homing;
        });
        Check(s.ahead.size() == 1 && s.ahead[0].reason == Reason::Homing, "homing seen in the start-up: homing");
        Scene grab = scene;
        grab.a.attack = evade::Attack::Throw;
        s = PlayAll(j, grab, Sidestep(8));
        Check(s.ahead.size() == 1 && s.ahead[0].reason == Reason::Throw, "a throw: throw");
        Scene far = scene;
        far.d.x = 120;  // 134 cm away at the first active frame, 128 now
        s = PlayAll(j, far, Sidestep(8));
        Check(s.ahead.size() == 1 && s.ahead[0].reason == Reason::OutOfRange && s.ahead[0].distance > 130,
              "out of range at the first active frame, extrapolated (in range now): out of range");
        Scene side = scene;
        side.d.y = 80;
        side.a.facingKnown = true;
        s = PlayAll(j, side, Sidestep(8));
        Check(s.ahead.size() == 1 && s.ahead[0].reason == Reason::NotInLine,
              "off the axis from the start: not in line");
        s = PlayAll(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f >= 8) d.step = Step::Sidestep, d.y = 3.0F * static_cast<float>(f - 7);  // 15 off at frame 12
        });
        Check(s.ahead.size() == 1 && s.ahead[0].reason == Reason::StillInLine && One(s.verdicts, Reason::Evaded),
              "a step too slow to leave the axis by the first active frame: still in line ahead, then an evade");
    }
    {
        // A move that ends after its anticipated verdict, before its first active frame: left unanswered.
        evade::Judge j(Ahead2());
        const Told s = PlayAll(j, scene, Sidestep(8), 11);
        Check(s.ahead.size() == 1 && s.verdicts.empty() && s.unanswered.size() == 1 &&
                  s.unanswered[0].reason == Reason::Evaded,
              "the move cut at its frame 11: no verdict, its anticipated one left unanswered");
        Check(evade::Outcome(s.FirstUnanswered(), nullptr, "P2", "P1") ==
                  "ANTICIPATED P2 vs P1 move 1452 active 12-14: JUST 2 frame(s) ahead -> the move ended before its "
                  "first active frame",
              evade::Outcome(s.FirstUnanswered(), nullptr, "P2", "P1"));
        evade::Judge k(Ahead2());
        const Told t = PlayAll(k, scene, Sidestep(8), 9);
        Check(t.ahead.empty() && t.unanswered.empty(), "cut at its frame 9, before the decision: nothing");
    }
    {
        // Rollbacks: one that undoes the decision gives it again in the replay; one after it keeps it.
        evade::Judge j(Ahead2());
        Told s;
        auto feed = [&](evade::Judge& k, uint32_t f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            Sidestep(8)(f, a, d);
            s.Feed(k, a, d);
        };
        for (uint32_t f = 1; f <= 11; ++f) feed(j, f);
        j.Rewind(3);  // back to frame 8
        for (uint32_t f = 9; f <= 16; ++f) feed(j, f);
        Check(s.ahead.size() == 2 && s.at == std::vector<uint32_t>{10, 10} &&
                  evade::Describe(s.ahead[0], "P2", "P1") == evade::Describe(s.ahead[1], "P2", "P1") &&
                  One(s.verdicts, Reason::Evaded) && s.verdicts[0].anticipated,
              "a rollback past the decision: given again at frame 10 of the replay, the same");
        evade::Judge k(Ahead2());
        s = Told{};
        for (uint32_t f = 1; f <= 12; ++f) feed(k, f);
        k.Rewind(1);
        for (uint32_t f = 12; f <= 16; ++f) feed(k, f);
        Check(s.ahead.size() == 1 && One(s.verdicts, Reason::Evaded) && s.verdicts[0].anticipated,
              "a rollback after the decision: kept, not given again");
        evade::Judge l(Ahead2());
        s = Told{};
        for (uint32_t f = 1; f <= 9; ++f) feed(l, f);
        l.Rewind(4);  // back to frame 5: D's step (from 8) undone
        for (uint32_t f = 6; f <= 16; ++f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            s.Feed(l, a, d);  // the replay: D stands
        }
        Check(s.ahead.size() == 1 && s.ahead[0].reason == Reason::NotStepping && s.ahead[0].steppedFrom == 0,
              "a rollback that undoes D's step: not stepping in the replay");
    }
    {
        // What the attacks do to D's afterimage: shown at the anticipated EVADE (frame 10), which the verdict (15)
        // confirms; taken away as soon as the attack touches D, or when the verdict refuses it (homing seen after the
        // decision, out of range at the first active frame though it would have been in range as D went), or when the
        // attack ends before its first active frame; shown at the verdict when the anticipated verdict did not (a step
        // begun after the decision, or still in line then), or when none was given (evade_ahead 0).
        evade::Judge j(Ahead2());
        const std::string evaded = CuesOf(j, scene, Sidestep(8));
        const std::string hit = CuesOf(j, scene, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f >= 12) d.contact = Contact::Hit;
        });
        const std::string blocked = CuesOf(j, scene, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f >= 13) d.contact = Contact::Blocked;
        });
        Scene homing = scene;
        homing.a.tracking = evade::Tracking::Unknown;
        const std::string homed = CuesOf(j, homing, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f == 11) a.tracking = evade::Tracking::Homing;
        });
        Scene far = scene;
        far.d.x = 110;  // 116 cm at the decision, 125 at the first active frame as D goes, 143 as it went
        const std::string distant = CuesOf(j, far, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f >= 11) d.x += 20;
        });
        const std::string cut = CuesOf(j, scene, Sidestep(8), 11);
        Check(evaded == " ahead@10" && hit == " ahead@10 refused@12(hit)" &&
                  blocked == " ahead@10 refused@13(blocked)" && homed == " ahead@10 refused@15(homing)" &&
                  distant == " ahead@10 refused@15(out_of_range)" && cut == " ahead@10 ended@end",
              "shown ahead, kept by the verdict, or taken away:" + evaded + " |" + hit + " |" + blocked + " |" + homed +
                  " |" + distant + " |" + cut);
        const std::string late = CuesOf(j, scene, Sidestep(11));
        const std::string inLine = CuesOf(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f >= 10) d.step = Step::Sidestep, d.y = 2;
        });
        evade::Rules none;
        none.ahead = 0;
        evade::Judge k(none);
        const std::string reactive = CuesOf(k, scene, Sidestep(8));
        const std::string standing = CuesOf(j, scene, [](uint32_t, Fighter&, Fighter&) {});
        Check(late == " verdict@15" && inLine == " verdict@15" && reactive == " verdict@15" && standing.empty(),
              "shown at the verdict when the anticipated verdict did not show it, or none was given; nothing without "
              "an evade:" +
                  late + " |" + inLine + " |" + reactive + " |" + standing);
        Scene quick = scene;  // active from frame 1: given at it, 0 ahead, then touched at once
        quick.a.activeStart = quick.a.activeEnd = 1;
        quick.a.facingKnown = true;  // D 26.6 degrees off A's facing
        const std::string touched = CuesOf(
            j, quick,
            [](uint32_t f, Fighter&, Fighter& d) {
                d.step = Step::Sidestep;
                d.y = 50;
                if (f == 1) d.contact = Contact::Hit;
            },
            4);
        const std::string missed = CuesOf(
            j, quick,
            [](uint32_t, Fighter&, Fighter& d) {
                d.step = Step::Sidestep;
                d.y = 50;
            },
            4);
        Check(touched.empty() && missed == " ahead@1",
              "shown and touched at the same frame: no cue; not touched: shown ahead |" + touched + " |" + missed);
        Scene second = scene;  // a chain: 1452 evaded ahead, then 1453 anticipated on the same step, hit
        second.a.move = 1453;
        second.a.activeStart = 9;
        second.a.activeEnd = 10;
        second.a.facingKnown = true;
        evade::Judge c(Ahead2());
        std::string chain = CuesOf(c, scene, Sidestep(8), 16);
        chain += CuesOf(c, second, [](uint32_t f, Fighter&, Fighter& d) {
            d.step = Step::Sidestep;
            d.y = 6.0F * static_cast<float>(f);  // 28.4 degrees off at its first active frame
            if (f >= 9) d.contact = Contact::Hit;
        });
        Check(chain == " ahead@10 ahead@7 refused@9(hit)", "a chain: each attack's own cues:" + chain);
        const evade::Cue a{.kind = evade::Cue::Kind::Ahead, .move = 1552, .ahead = 2};
        const evade::Cue v{.kind = evade::Cue::Kind::Verdict, .move = 1552};
        const evade::Cue h{.kind = evade::Cue::Kind::Refused, .move = 1552, .why = Reason::Hit};
        const evade::Cue o{.kind = evade::Cue::Kind::Refused, .move = 1552, .why = Reason::OutOfRange};
        const evade::Cue e{.kind = evade::Cue::Kind::Ended, .move = 1552};
        const evade::Cue w{.kind = evade::Cue::Kind::Withdrawn, .move = 1552};
        const std::string said = evade::Describe(a, "P2", "P1") + " | " + evade::Describe(v, "P2", "P1") + " | " +
                                 evade::Describe(h, "P2", "P1") + " | " + evade::Describe(o, "P2", "P1") + " | " +
                                 evade::Describe(e, "P2", "P1") + " | " + evade::Describe(w, "P2", "P1");
        Check(said ==
                  "ANTICIPATE P2 vs P1 move 1552 (2 frame(s) before its first active frame) | EVADE P2 vs P1 move 1552 "
                  "(at the verdict) | P2 vs P1 move 1552 (hit after its anticipated EVADE) | P2 vs P1 move 1552 (the "
                  "verdict: out_of_range) | P2 vs P1 move 1552 (ended before its first active frame) | P2 vs P1 move "
                  "1552 (withdrawn by a rollback)",
              "what the log says of them: " + said);
        bool named = std::string(evade::Name(static_cast<evade::Cue::Kind>(evade::kCueKinds))) == "?";
        for (int i = 0; i < evade::kCueKinds; ++i)
            named = named && std::string(evade::Name(static_cast<evade::Cue::Kind>(i))) != "?";
        Check(named, "kCueKinds kinds, each with its name");
    }
    {
        // Rollbacks: a reveal in the frames undone is taken back (the replay shows it again if it evades again), the
        // current attack's or the one before's (its verdict given at the frame its move changed); one kept, or one
        // already taken back, makes no cue.
        auto feed = [&](evade::Judge& j, const Scene& from, uint32_t f, auto shape) {
            Fighter a = from.a, d = from.d;
            a.moveFrame = f;
            shape(f, a, d);
            j.Feed(a, d);
            return CuesAt(j, std::to_string(f));
        };
        evade::Judge j(Ahead2());
        std::string said;
        for (uint32_t f = 1; f <= 11; ++f) said += feed(j, scene, f, Sidestep(8));
        j.Rewind(3);  // back to frame 8: the reveal at 10 undone
        said += CuesAt(j, "R");
        for (uint32_t f = 9; f <= 16; ++f) said += feed(j, scene, f, Sidestep(8));
        evade::Judge k(Ahead2());
        std::string kept;
        for (uint32_t f = 1; f <= 12; ++f) kept += feed(k, scene, f, Sidestep(8));
        k.Rewind(1);  // back to 11: the reveal at 10 stands
        kept += CuesAt(k, "R");
        for (uint32_t f = 12; f <= 16; ++f) kept += feed(k, scene, f, Sidestep(8));
        Check(said == " ahead@10 withdrawn@R ahead@10" && kept == " ahead@10",
              "a rollback past the reveal takes it back, the replay shows it again; one after it keeps it:" + said +
                  " |" + kept);
        // a step begun after the decision, the move cut inside its window: shown at the move change
        evade::Judge l(Ahead2());
        std::string prior;
        for (uint32_t f = 1; f <= 13; ++f) prior += feed(l, scene, f, Sidestep(11));
        Scene next = scene;
        next.a.move = 1460;
        prior += feed(l, next, 1, Sidestep(11));
        l.Rewind(1);  // the move change undone: the verdict, and the reveal it gave
        prior += CuesAt(l, "R");
        l.Rewind(5);
        prior += CuesAt(l, "R2");
        Check(prior == " verdict@1 withdrawn@R", "the reveal of the attack before, undone: taken back, once:" + prior);
        evade::Judge m(Ahead2());  // a reveal taken back by the hit, then a rollback past both: no cue
        std::string twice;
        for (uint32_t f = 1; f <= 13; ++f)
            twice += feed(m, scene, f, [](uint32_t g, Fighter& a, Fighter& d) {
                Sidestep(8)(g, a, d);
                if (g >= 12) d.contact = Contact::Hit;
            });
        m.Rewind(5);
        twice += CuesAt(m, "R");
        Check(twice == " ahead@10 refused@12(hit)", "taken back already: the rollback says nothing more:" + twice);
    }
    {
        // Where D is from A, as C5 and C6 measure it: A at (10, 20) facing +y (90 degrees).
        Fighter a, d;
        a.x = 10, a.y = 20, a.yaw = 90, a.facingKnown = true;
        auto near = [](float v, float want) { return std::fabs(v - want) < 0.01F; };
        d.x = 10, d.y = 120;
        Check(near(evade::Distance(a, d), 100) && near(evade::AngleOff(a, d), 0), "D 100 cm ahead: 100 cm, 0 off");
        d.x = 110, d.y = 20;
        Check(near(evade::AngleOff(a, d), 90), "D beside A: 90 off");
        d.x = -90, d.y = 120;
        Check(near(evade::Distance(a, d), 141.42F) && near(evade::AngleOff(a, d), 45), "D ahead and aside: 45 off");
        d.x = 10, d.y = -80;
        Check(near(evade::AngleOff(a, d), 180), "D behind: 180 off");
        a.yaw = -270;
        Check(near(evade::AngleOff(a, d), 180), "a yaw a turn away (-270) is the same facing");
        Check(evade::AngleOff(a, a) == 0, "D where A stands: 0 off");
        a.facingKnown = false;
        Check(evade::AngleOff(a, d) == 0, "A's facing not known: 0 off");
    }
    {
        // The player data's values (TekkenBot's, to confirm on this build): unknown ones give the careful answer.
        Check(evade::AttackOf(0xA00005) == evade::Attack::High && evade::AttackOf(0x800002) == evade::Attack::Mid &&
                  evade::AttackOf(0x200001) == evade::Attack::Low &&
                  evade::AttackOf(0x60000A) == evade::Attack::Throw &&
                  evade::AttackOf(0xC00000) == evade::Attack::None && evade::AttackOf(12345) == evade::Attack::None,
              "attack types: high, mid, low, throw; recovering and unknown are no attack");
        Check(evade::TrackingOf(1) == evade::Tracking::Homing && evade::TrackingOf(2) == evade::Tracking::Homing &&
                  evade::TrackingOf(7) == evade::Tracking::Linear && evade::TrackingOf(999) == evade::Tracking::Unknown,
              "tracking: S+ and S home in, C goes straight, unknown stays unknown");
        Check(evade::StepOf(15) == Step::Sidestep && evade::StepOf(28) == Step::Sidewalk &&
                  evade::StepOf(12) == Step::None,
              "the defender's state: 15 sidestep, 28 sidewalk, 12 (walk) none");
        Check(evade::ContactOf(0) == Contact::None && evade::ContactOf(2) == Contact::Blocked &&
                  evade::ContactOf(12) == Contact::Hit && evade::ContactOf(77) == Contact::Hit,
              "hit outcome: none, blocked, hit; an unknown value counts as a contact");
        Check(std::string(evade::Name(evade::Attack::SpecialMid)) == "special mid" &&
                  std::string(evade::Name(evade::Tracking::Homing)) == "homing" &&
                  std::string(evade::Name(Step::Sidewalk)) == "sidewalk" &&
                  std::string(evade::Name(Contact::Blocked)) == "blocked",
              "what the log calls them: special mid, homing, sidewalk, blocked");
        bool named = std::string(evade::Name(static_cast<Reason>(evade::kReasons))) == "?";
        for (int r = 0; r < evade::kReasons; ++r)
            named = named && std::string(evade::Name(static_cast<Reason>(r))) != "?";
        Check(named, "kReasons reasons, each with its name (the counts of STATS EVADE go through them)");
    }
    {
        // When a step begins, on the complex states seen in game (2026-12-15): a step up (16 first, then 15), a step
        // down cut by a jab then a sidewalk, steps and sidewalks one after the other, a crouch (0, 16, 12, 3) and a
        // jump (16), a block (11). Only a frame of 15 or 28 after a frame of neither starts one.
        const uint32_t states[] = {0, 16, 16, 16, 15, 15, 15, 16, 0,  15, 5,  10, 28, 28, 15, 28,
                                   0, 16, 12, 3,  0,  16, 16, 0,  11, 0,  28, 15, 28, 15, 16, 0};
        evade::StepWatch w;
        std::string starts;
        for (uint64_t f = 0; f < std::size(states); ++f)
            if (w.Feed(evade::StepOf(states[f]), f)) starts += " " + std::to_string(f);
        Check(starts == " 4 9 12 26", "steps start at 4 (after 16), 9, 12 (after a jab), 26, nowhere else:" + starts);
        Check(!w.Since(), "no step at the end: none going on");
        evade::StepWatch r;
        for (uint64_t f = 0; f <= 12; ++f) r.Feed(f >= 4 ? Step::Sidestep : Step::None, f);
        r.Rewind(6);
        Check(r.Since() == 4u, "a rollback to frame 6 keeps a step begun at 4");
        r.Rewind(3);
        Check(!r.Since() && r.Feed(Step::Sidestep, 4) && r.Since() == 4u,
              "a rollback to frame 3 forgets it: the replay starts it again");
        evade::StepWatch e;  // fed as the echo feeds it: a frame counter that goes back as it comes, no Rewind
        for (uint64_t f = 0; f <= 12; ++f) e.Feed(f >= 4 ? Step::Sidestep : Step::None, f);
        Check(!e.Feed(Step::Sidestep, 4) && !e.Feed(Step::Sidestep, 5) && e.Since() == 4u,
              "frames 4 and 5 played again with no Rewind: the step going on does not start again");
        Check(!e.Feed(Step::Sidestep, 1), "the counter starting again at 1 during the step: it does not start again");
    }
    return testing::Verdict();
}

}  // namespace

#ifdef _WIN32
int wmain() { return Run(); }
#else
int main() { return Run(); }
#endif
