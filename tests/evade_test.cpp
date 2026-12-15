// Checks the evade rule on made-up frame sequences, one per case of the design: an evade (just or not), a hit, a
// block, no step, too far, not in line, still in line, a homing move, a throw, a move cut before its first active
// frame, a chain, frames skipped, a tracking move with the facing known, moves that are not attacks, and rollbacks
// (a replay gives the same verdict; a verdict given in the frames undone is withdrawn). No Windows: runs on Linux too.
#include <cmath>
#include <optional>
#include <string>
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
    for (const evade::Verdict& x : v) out += " | " + evade::Describe(x);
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
        Check(Said(v).find("EVADE move 1452 active 12-14") != std::string::npos &&
                  Said(v).find("JUST") != std::string::npos,
              "the log line says it" + Said(v));
    }
    {
        evade::Judge j;
        auto v = Play(j, scene, Sidestep(1));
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
        evade::Rules rules;
        rules.maxDistance = 150;
        evade::Judge j(rules);
        Scene far = scene;
        far.d.x = 300;
        auto v = Play(j, far, Sidestep(8));
        Check(One(v, Reason::OutOfRange), "too far at the first active frame: out of range" + Said(v));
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
        Check(One(v, Reason::Evaded) && v[0].move == 1452,
              "a move cut inside its window is decided when it ends" + Said(v));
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
        bool withdrawn = false;
        auto feed = [&](uint32_t f) {
            Fighter a = scene.a, d = scene.d;
            a.moveFrame = f;
            Sidestep(8)(f, a, d);
            if (auto x = j.Feed(a, d)) v.push_back(*x);
        };
        for (uint32_t f = 1; f <= 16; ++f) feed(f);
        withdrawn = j.Rewind(8);
        for (uint32_t f = 9; f <= 20; ++f) feed(f);
        Check(v.size() == 2 && withdrawn && v[1].reason == Reason::Evaded && v[1].just && v[1].stepLead == 4,
              "a rollback past the verdict withdraws it, the replay gives it again" + Said(v));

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
    }
    return testing::Verdict();
}

}  // namespace

#ifdef _WIN32
int wmain() { return Run(); }
#else
int main() { return Run(); }
#endif
