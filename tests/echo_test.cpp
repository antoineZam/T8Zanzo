// Checks the delayed echo on made-up sidesteps and on steps measured in game: the ring (the copy shown holds the
// fighter of `delay` frames ago, the copy written is never the one shown), a step followed late then frozen on the last
// pose it replayed, never on the fighter standing still, whatever the delay; another movement after it, followed from
// where it stopped without a jump; a step during the echo; a crouch (no step), a slow step, two still frames inside a
// step, a restart, an echo shorter than its delay, the fade (whole for half its life, then down to 0), and what the
// log says. No Windows: runs on Linux too.
#include <functional>
#include <string>
#include <vector>

#include "../src/echo.h"
#include "testing.h"

using namespace zanzo;
using echo::Echo;
using echo::Sample;
using testing::Check;

namespace {

// The fighter at frame k of the echo: still for 3 frames, 6 cm a frame sideways from frame 3 to frame 20, still after.
Sample Sidestep(int k) {
    Sample s;
    s.y = 6.0 * (k < 3 ? 0 : k > 20 ? 18 : k - 2);
    s.move = k < 1 ? 32769 : k < 3 ? 99 : k < 30 ? 2258 : 32769;
    return s;
}

// A trajectory from how far the body moved at each frame after the first (as GHOST_ECHO's "per frame" says), still
// after the last. `moved` must outlive it.
std::function<Sample(int)> Measured(const std::vector<double>& moved) {
    return [&moved](int k) {
        Sample s;
        for (int i = 0; i < k && i < static_cast<int>(moved.size()); ++i) s.y += moved[static_cast<size_t>(i)];
        return s;
    };
}

// The ring as the game would hold it: the frame each copy holds and whether it is shown.
struct Ring {
    int holds[echo::kMaxDelay + 1] = {};
    bool shown[echo::kMaxDelay + 1] = {};
    bool ok = true;      // a copy written while shown, or two shown at once
    int visible = -1;    // the frame shown after the last step (-1: none)
    int lastShown = -1;  // the last frame ever shown
    Ring() {
        for (int& h : holds) h = -1;
    }
    void Apply(const echo::Step& st, int k) {
        if (st.hide >= 0) shown[st.hide] = false;
        if (st.write >= 0) {
            ok = ok && !shown[st.write];
            holds[st.write] = k;
        }
        if (st.show >= 0) shown[st.show] = true;
        int count = 0;
        visible = -1;
        for (int i = 0; i <= echo::kMaxDelay; ++i)
            if (shown[i]) {
                ++count;
                visible = holds[i];
            }
        ok = ok && count <= 1;
        if (visible >= 0) lastShown = visible;
    }
};

// Feeds frames 0 to `frames` - 1 of a trajectory; `each` sees the ring after every frame.
Ring Play(Echo& e, const echo::Rules& rules, const std::function<Sample(int)>& at, int frames,
          const std::function<void(int, const Ring&, const echo::Step&)>& each = nullptr) {
    Ring ring;
    e.Start(rules);
    for (int k = 0; k < frames; ++k) {
        const echo::Step st = e.Feed(at(k));
        ring.Apply(st, k);
        if (each) each(k, ring, st);
    }
    return ring;
}

int Run() {
    {
        // The ring's arithmetic, for every delay: the copy shown holds the frame `delay` ago (the first before that),
        // the copy written is never the one shown, and the copy that stops being shown is the one written then.
        bool ok = true;
        for (int d = 1; d <= echo::kMaxDelay; ++d) {
            int holds[echo::kMaxDelay + 1];
            for (int k = 0; k < 200; ++k) {
                holds[echo::Written(k, d)] = k;
                ok = ok && holds[echo::Shown(k, d)] == (k < d ? 0 : k - d);
                if (k > 0) ok = ok && echo::Written(k, d) != echo::Shown(k, d);
                if (k > 0 && echo::Shown(k, d) != echo::Shown(k - 1, d))
                    ok = ok && echo::Shown(k - 1, d) == echo::Written(k, d);
            }
        }
        Check(ok && echo::Slots(8) == 9 && echo::Slots(echo::kMaxDelay) == 31,
              "the ring: delay + 1 copies, the one shown is `delay` frames old, never the one written");
    }
    {
        // A sidestep, 8 frames late, 40 frames of life: it follows, freezes, fades, goes.
        Echo e;
        echo::Rules r;
        r.delay = 8;
        r.life = 40;
        bool late = true;
        int overAt = -1;
        const Ring ring = Play(e, r, Sidestep, 45, [&](int k, const Ring& g, const echo::Step& st) {
            if (k < 23) late = late && g.visible == (k < 8 ? 0 : k - 8);
            if (st.over) overAt = k;
        });
        Check(ring.ok && late, "it shows the fighter of 8 frames ago (of the first frame before), one copy at a time");
        Check(e.Ended() == echo::End::Stopped && e.FrozenOn() == 14 && ring.lastShown == 14,
              "the step stops at frame 20, seen still at 23: it froze on frame 14 | " + e.Describe());
        Check(overAt == 40 && ring.visible == -1 && !e.On(), "its time is up at frame 40: hidden");
        Check(Sidestep(14).y < Sidestep(20).y, "frozen short of where the fighter stopped");
    }
    {
        // Whatever the delay, it never shows the fighter standing still after the step (from delay 2: with one frame
        // of delay the echo is the fighter).
        bool ok = true;
        std::string bad;
        for (int d = 2; d <= echo::kMaxDelay; ++d) {
            Echo e;
            echo::Rules r;
            r.delay = d;
            r.life = 80;
            const Ring ring = Play(e, r, Sidestep, 80);
            if (!ring.ok || ring.lastShown > 20 || !e.Frozen()) {
                ok = false;
                bad += " " + std::to_string(d);
            }
        }
        Check(ok, "delays 2 to 30: frozen within the step, never on the fighter standing still" + bad);
    }
    {
        // No step: a crouch (the body stays), or a body that only trembles.
        Echo e;
        echo::Rules r;
        Play(e, r, [](int) { return Sample{}; }, 30);
        Check(e.Ended() == echo::End::NeverMoved && e.FrozenOn() == 6,
              "a crouch: no frame of a step by frame 15, frozen on frame 6 | " + e.Describe());
        Play(e, r, [](int k) { return Sample{0.3 * (k % 2), 0, 0, 0}; }, 30);
        Check(e.Ended() == echo::End::NeverMoved, "under 0.5 a frame: no step");
    }
    {
        // A slow step (1 cm a frame) ends as a fast one; two frames without movement inside a step do not end it.
        Echo e;
        echo::Rules r;
        Play(e, r, [](int k) { return Sample{0, k < 20 ? 1.0 * k : 20.0, 0, 0}; }, 40);
        Check(e.Ended() == echo::End::Stopped && e.FrozenOn() == 14, "a slow step | " + e.Describe());
        Play(e, r, [](int k) { return Sample{0, k == 10 || k == 11 ? 6.0 * 9 : 6.0 * k, 0, 0}; }, 30);
        Check(!e.Frozen(), "two still frames inside the step: it goes on following | " + e.Describe());
    }
    {
        // Two of Reina's steps measured in game (2026-12-15, cm a frame from the up or down tap that started the echo
        // then, GHOST_ECHO lines). A down step: frozen as in game. A tap at the end of another move: that move's last
        // frame, a pause, then the step; it froze at frame 4 on its first copy, it now waits for the step.
        const std::vector<double> down = {0.0, 2.0, 2.6, 4.6, 6.5, 7.7, 9.0, 8.9, 10.4, 9.4, 8.5, 7.3, 6.1, 4.6,
                                          3.6, 2.9, 2.4, 2.0, 1.8, 1.6, 1.5, 1.6, 1.6,  1.7, 1.7, 1.7, 1.6, 1.4};
        const std::vector<double> late = {5.1, 0.7, 0.2, 0.7, 1.7, 5.0, 6.8, 7.9, 9.0, 8.9, 10.4,
                                          9.4, 1.8, 1.5, 1.6, 1.7, 2.0, 2.3, 2.6, 2.8, 2.9, 3.0};
        Echo e;
        echo::Rules r;
        r.life = 60;
        Play(e, r, Measured(down), 30);
        Check(e.Ended() == echo::End::Stopped && e.FrozenOn() == 11,
              "a down step: frozen on frame 11 | " + e.Describe());
        Play(e, r, Measured(late), 24);
        Check(e.Describe().find("; frozen at 15 on frame 6 (stopped), follows again at 18 |") != std::string::npos,
              "a tap at the end of another move: no stop before frame 10, frozen on frame 6, then it follows the "
              "movement after the step | " +
                  e.Describe());
    }
    {
        // Another movement after the step (another step, a dash): the frozen echo follows it, from the frame it
        // stopped on, with no jump and without the frames where the fighter stood still; then it stops again.
        auto twice = [](int k) {
            Sample s = Sidestep(k);
            if (k >= 35) s.y += 6.0 * (k < 45 ? k - 34 : 10);  // moves again from frame 35 to 44
            return s;
        };
        Echo e;
        echo::Rules r;
        r.life = 80;
        bool order = true, skipped = true;
        int last = -1;
        const Ring ring = Play(e, r, twice, 70, [&](int, const Ring& g, const echo::Step&) {
            order = order && g.visible >= last;  // never back in time
            skipped = skipped && !(g.visible >= 23 && g.visible <= 34);
            last = g.visible;
        });
        Check(ring.ok && order && skipped,
              "frozen on frame 14 from frame 23, it follows again at 35: frames 15 to 22, then 35 on, never the pause");
        Check(e.Ended() == echo::End::Stopped && e.FrozenOn() == 38 && ring.lastShown == 38 && e.Followed() == 34,
              "then frozen again on frame 38, before the second stop (45) | " + e.Describe());
        Check(e.Describe().find("; frozen at 23 on frame 14 (stopped), follows again at 35, frozen at 47 on frame 38 "
                                "(stopped)") != std::string::npos,
              "the log says each freeze and each new movement");
    }
    {
        // A step during the echo: it goes on (no new echo), noted for the log.
        Echo e;
        echo::Rules r;
        e.Start(r);
        for (int k = 0; k < 14; ++k) e.Feed(Sidestep(k));
        e.Stepped();
        const echo::Step next = e.Feed(Sidestep(14));
        Check(next.write == echo::Written(14, 8) && e.Describe().find("steps at 0 14,") != std::string::npos,
              "a step at frame 14: the echo goes on | " + e.Describe());
    }
    {
        // A new echo (once the last one is over): the copy shown goes, the new echo starts from the fighter as it is.
        Echo e;
        echo::Rules r;
        Play(e, r, Sidestep, 15);
        const int shown = e.Shown();
        const int hide = e.Start(r);
        const echo::Step first = e.Feed(Sidestep(0));
        Check(shown >= 0 && hide == shown && first.hide == -1 && first.write == 0 && first.show == 0 && e.Age() == 0,
              "a restart hides the copy shown, then writes and shows copy 0");
        Check(e.Stop() == 0 && !e.On() && e.Feed(Sidestep(1)).write == -1 && e.Stop() == -1,
              "stopped: its copy hidden, nothing more");
    }
    {
        // Shorter than its delay: its first copy until the end.
        Echo e;
        echo::Rules r;
        r.delay = 8;
        r.life = 5;
        bool same = true;
        const Ring ring = Play(e, r, Sidestep, 6, [&](int k, const Ring& g, const echo::Step&) {
            if (k < 5) same = same && g.visible == 0;
        });
        Check(same && ring.visible == -1 && !e.On(), "a life of 5, a delay of 8: the first copy, then hidden");
        r.delay = 0;
        e.Start(r);
        Check(e.RulesInForce().delay == 1, "a delay under 1 frame: 1");
        r.delay = 99;
        e.Start(r);
        Check(e.RulesInForce().delay == echo::kMaxDelay, "a delay over 30 frames: 30");
    }
    {
        // The fade, and the log's line.
        Echo e;
        echo::Rules r;
        r.life = 40;
        e.Start(r);
        e.Feed(Sidestep(0));
        float fade[40];
        fade[0] = e.Fade();
        for (int k = 1; k < 40; ++k) {
            e.Feed(Sidestep(k));
            fade[k] = e.Fade();
        }
        bool whole = true, down = true;
        for (int k = 0; k <= 20; ++k) whole = whole && fade[k] == 1.0F;
        for (int k = 21; k < 40; ++k) down = down && fade[k] < fade[k - 1] && fade[k] > 0;
        Check(whole && down && fade[30] == 0.5F && fade[39] == 0.05F,
              "the fade: whole for the first half (frames 0 to 20 of 40), then down to 0.5 at 30, 0.05 at 39");
        const std::string said = e.Describe();
        Check(
            said.find("steps at 0, first move 32769, moves 99@1 2258@3 32769@30") != std::string::npos &&
                said.find("moving from 3 (108.0 in all); frozen at 23 on frame 14 (stopped) |") != std::string::npos &&
                said.find("per frame: 0.0 0.0 6.0 6.0") != std::string::npos,
            "the log says the moves, the movement and the freeze: " + said);
    }
    return testing::Verdict();
}

}  // namespace

#ifdef _WIN32
int wmain() { return Run(); }
#else
int main() { return Run(); }
#endif
