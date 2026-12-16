// Checks the evade rule on made-up frame sequences, one per case of the design: an evade (just or not), a hit, a
// block, no step, too far, not in line, still in line, a homing move, a throw, a move cut before its first active
// frame, the cases measured in Practice that set the thresholds (a jab turning toward D during its start-up, the 2nd
// hit of a string after an evade, the range), a chain, the hit of a move shown as the next one starts, frames skipped,
// a move first seen past its window, a tracking move with the facing known, moves that are not attacks, rollbacks (a
// replay gives the same verdict; a verdict given in the frames undone is withdrawn and given back, also once its move
// is over; a move's end played again gives none), when an evade may still come (what D's afterimage waits for), the
// player data's values and their names, when a step begins on the states seen in game, the distance and the angle off
// A's facing. No Windows: runs on Linux too.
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

bool One(const std::vector<evade::Verdict>& v, Reason r) { return v.size() == 1 && v[0].reason == r; }
std::string Said(const std::vector<evade::Verdict>& v) {
    std::string out;
    for (const evade::Verdict& x : v) out += " | " + evade::Describe(x, "P2", "P1");
    return out.empty() ? " | nothing" : out;
}

int Run() {
    const Scene scene;
    {
        evade::Judge j;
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
        evade::Judge j;  // D steps from A's frame 1, slowly at first: 60 off the axis at the first active frame
        auto v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            d.step = Step::Sidestep;
            d.y = 5.0F * static_cast<float>(f);
        });
        Check(One(v, Reason::Evaded) && !v[0].just && v[0].stepLead == 11,
              "an early sidestep: an evade, not just" + Said(v));
    }
    {
        evade::Judge j;
        auto v = Play(j, scene, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f >= 12) d.contact = Contact::Hit;
        });
        Check(One(v, Reason::Hit), "touched while stepping: hit" + Said(v));
    }
    {
        evade::Judge j;
        auto v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f >= 13) d.contact = Contact::Blocked;
        });
        Check(One(v, Reason::Blocked), "blocked: no evade" + Said(v));
    }
    {
        evade::Judge j;
        auto v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f == 15) d.contact = Contact::Hit;  // the outcome shows on the frame after the window
        });
        Check(One(v, Reason::Hit), "a contact seen on the deciding frame counts" + Said(v));
    }
    {
        evade::Judge j;
        auto v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f >= 8) d.y = 6.0F * static_cast<float>(f - 7);  // off the axis, but walking, not a sidestep
        });
        Check(One(v, Reason::NotStepping), "off the axis without a sidestep: not stepping" + Said(v));
    }
    {
        evade::Judge j;
        Scene far = scene;
        far.d.x = 120;  // 134 away at the first active frame: Reina's jab hit up to 110 cm, was blocked at 122
        auto v = Play(j, far, Sidestep(8));
        Check(One(v, Reason::OutOfRange) && v[0].distance > 130,
              "farther than 130 cm at the first active frame: out of range" + Said(v));
        evade::Rules any;
        any.maxDistance = 0;
        evade::Judge k(any);
        v = Play(k, far, Sidestep(8));
        Check(One(v, Reason::Evaded), "evade_max_distance 0: any distance" + Said(v));
    }
    {
        evade::Judge j;
        Scene side = scene;
        side.d.y = 80;  // 39 degrees off when the move starts
        Fighter& a = side.a;
        a.facingKnown = true;  // A faces +x: D is off its axis from the start
        auto v = Play(j, side, Sidestep(8));
        Check(One(v, Reason::NotInLine) && v[0].angleAtStart > 30,
              "off the axis from the start: not in line" + Said(v));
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
        evade::Judge j;
        auto v = Play(j, turn, shape);
        Check(One(v, Reason::Evaded) && std::fabs(v[0].angleAtStart - 25) < 0.1F && v[0].angleAtActive > 25,
              "a jab that starts 25 degrees off D and turns toward it, sidestepped: an evade" + Said(v));
        evade::Rules placeholder;
        placeholder.startAngle = 15;
        evade::Judge k(placeholder);
        v = Play(k, turn, shape);
        Check(One(v, Reason::NotInLine), "with the placeholder of 15 degrees it was not in line" + Said(v));
    }
    {
        // The 2nd hit of a string after an evade: D is where the 1st hit's step took it, 42.8 degrees off A's facing
        // when the move starts (seen in game), and still stepping: not in line, one evade for one step.
        Scene second = scene;
        second.a.facingKnown = true;
        second.d.x = 71 * std::cos(42.8F * std::numbers::pi_v<float> / 180);
        second.d.y = 71 * std::sin(42.8F * std::numbers::pi_v<float> / 180);
        second.d.step = Step::Sidewalk;
        evade::Judge j;
        auto v = Play(j, second, [](uint32_t f, Fighter&, Fighter& d) { d.y += 4.0F * static_cast<float>(f - 1); });
        Check(One(v, Reason::NotInLine) && std::fabs(v[0].angleAtStart - 42.8F) < 0.1F,
              "the 2nd hit of a string, D already 42.8 degrees off when it starts: not in line" + Said(v));
    }
    {
        evade::Judge j;
        auto v = Play(j, scene, [](uint32_t f, Fighter&, Fighter& d) {
            if (f >= 10) d.step = Step::Sidestep, d.y = 2;  // a sidestep that barely moves
        });
        Check(One(v, Reason::StillInLine), "a sidestep still on the axis: still in line" + Said(v));
    }
    {
        evade::Judge j;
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
        evade::Judge j;
        auto v = Play(j, scene, Sidestep(8), 9);  // A's move cut at its frame 9 (back to neutral)
        Check(v.empty(), "a move cut before its first active frame: nothing" + Said(v));
        Scene walk = scene;
        walk.a.attack = evade::Attack::None;
        walk.a.activeStart = walk.a.activeEnd = 0;
        v = Play(j, walk, Sidestep(8));
        Check(v.empty(), "a move that is not an attack: nothing" + Said(v));
    }
    {
        evade::Judge j;  // a chain: 1452 evaded, then 1453 hits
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
        evade::Judge j;  // the move leaves its window for another move: decided then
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
        evade::Judge j;  // seen in Practice: the 2nd hit of a string comes out on the frame the 1st one's hit shows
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
        evade::Judge j;  // frames 11 and 12 never seen (a hitch): the first active frame is the first seen after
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
        evade::Judge j;  // A turns to follow D (a tracking move): with its facing known, D stays in line
        Scene track = scene;
        track.a.facingKnown = true;
        auto v = Play(j, track, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            a.yaw = static_cast<float>(std::atan2(d.y, d.x) * 180.0 / 3.14159265358979);
        });
        Check(One(v, Reason::StillInLine), "a move that turns with D: still in line" + Said(v));
    }
    {
        // Rollback: frames 9 to 16 undone and replayed the same way: the same single verdict, withdrawn once.
        evade::Judge j;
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

        evade::Judge k;  // rolled back before the move started: it starts again from its first frame
        v.clear();
        for (uint32_t f = 1; f <= 6; ++f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            if (auto x = k.Feed(a, d)) v.push_back(*x);
        }
        withdrawn = k.Rewind(10);
        auto w = Play(k, scene, Sidestep(8));
        Check(v.empty() && !withdrawn && One(w, Reason::Evaded) && w[0].just, "a rollback before the move" + Said(w));

        evade::Judge m;  // a hit undone by the rollback, not there in the replay: an evade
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

        evade::Judge n;  // a hit, then a rollback to before the move: the hit is given back, the replay is an evade
        auto hit = Play(n, scene, [](uint32_t f, Fighter& a, Fighter& d) {
            Sidestep(8)(f, a, d);
            if (f >= 12) d.contact = Contact::Hit;
        });
        withdrawn = n.Rewind(25);
        w = Play(n, scene, Sidestep(8));
        Check(One(hit, Reason::Hit) && withdrawn && withdrawn->reason == Reason::Hit && One(w, Reason::Evaded),
              "a rollback to before a move decided gives its verdict back" + Said(hit) + Said(w));

        evade::Judge q;  // a rollback across the end of a move decided before it: its end played again, no 2nd verdict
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
        // Whether an evade may still come (D's afterimage waits for it): from the first active frame (12) of a move
        // sidestepped to its verdict (15), also once D's step is over (seen in Practice: D jabbed out of it on the
        // deciding frame); from no frame on after a contact, or with D not stepping; not after a rollback before the
        // first active frame.
        auto pending = [&](evade::Judge& j, auto shape, uint32_t frames) {
            std::string at;
            for (uint32_t f = 1; f <= frames; ++f) {
                Fighter a = scene.a, d = scene.d;
                a.moveFrame = f;
                shape(f, a, d);
                const std::optional<evade::Verdict> v = j.Feed(a, d);
                if (j.Pending()) at += " " + std::to_string(f);
                if (v) at += std::string(" -> ") + evade::Name(v->reason);
            }
            return at;
        };
        evade::Judge j, k, l, m, n;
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
        Check(
            evaded == " 12 13 14 -> evaded" && left == evaded && hit == " 12 -> hit" && standing == " -> not_stepping",
            "an evade may still come from the first active frame to the verdict, D's step over or not; not after "
            "a contact, nor with D not stepping:" +
                evaded + " |" + left + " |" + hit + " |" + standing);
        const std::string before = pending(n, Sidestep(8), 13);
        n.Rewind(3);  // back to frame 10: the first active frame is undone
        Check(before == " 12 13" && !n.Pending(), "a rollback before the first active frame: no evade to wait for");
    }
    {
        evade::Judge j;  // frames 1 to 12 never seen: the move's start is missed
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
