// Checks the delayed echo on made-up sidesteps and on steps measured in game: the ring (the copy shown holds the
// fighter of `delay` frames ago, the copy written is never the one shown), a step followed late then frozen on the last
// pose it replayed, never on the fighter standing still, whatever the delay; another movement after it, followed from
// where it stopped without a jump; a step during the echo; a crouch (no step), a slow step, two still frames inside a
// step, a restart, an echo shorter than its delay, the fade (whole for half its life, then down to 0), and what the
// log says; an echo shown from its first frame (on every step) goes on whatever awaits it. An echo hidden until an
// evade (detection step 6): the ring goes on unseen; a reveal shows the fighter of `delay` frames ago at once, early or
// as late as seen in Practice, and its life counts from there; dropped once nothing awaits it, unseen; a withdrawn
// reveal fades it out over 4 frames, following the fighter, then hides it, a later one shows it for a whole life; a
// reveal during the fade brings it back whole; reveals counted (a 2nd one while shown holds it too); a cancel of 1
// frame hides it at once. No Windows: runs on Linux too.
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

// What the echoes shown from their first frame are fed: whatever awaits them, they go on (only a hidden one ends then).
constexpr bool kNothingAwaits = false;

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

// The ring as the game holds it: the frame each copy holds, and the one shown, made the echo's once a pass's calls
// are made (as src/ghosts.cpp does).
struct Ring {
    int holds[echo::kMaxDelay + 1] = {};
    bool ok = true;      // a copy written that is then the one shown (but the first, shown once written)
    int visible = -1;    // the frame shown after the last call (-1: none)
    int lastShown = -1;  // the last frame ever shown
    Ring() {
        for (int& h : holds) h = -1;
    }
    void Apply(const Echo& e, const echo::Step& st, int k) {
        if (st.write >= 0) {
            ok = ok && (st.write != e.Showing() || e.Followed() == 0);
            holds[st.write] = k;
        }
        Sync(e);
    }
    void Sync(const Echo& e) {
        const int copy = e.Showing();
        visible = copy >= 0 ? holds[copy] : -1;
        if (visible >= 0) lastShown = visible;
    }
};

// Feeds frames 0 to `frames` - 1 of a trajectory; `each` sees the ring after every frame.
Ring Play(Echo& e, const echo::Rules& rules, const std::function<Sample(int)>& at, int frames,
          const std::function<void(int, const Ring&, const echo::Step&)>& each = nullptr) {
    Ring ring;
    e.Start(rules);
    for (int k = 0; k < frames; ++k) {
        const echo::Step st = e.Feed(at(k), kNothingAwaits);
        ring.Apply(e, st, k);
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
        // then, GHOST_ECHO lines). A down step: it goes on at 1.4 to 2 cm a frame to frame 28, then stops; the echo
        // follows it to the end and freezes on frame 22 (the rule before froze on frame 11, in the middle of the step,
        // the fighter going on). A tap at the end of another move: that move's last frame, a slow frame, then the
        // step, slower again after it (1.5 to 3 cm a frame): followed all along (the rule before froze at 15 on frame
        // 6 and followed again at 18).
        const std::vector<double> down = {0.0, 2.0, 2.6, 4.6, 6.5, 7.7, 9.0, 8.9, 10.4, 9.4, 8.5, 7.3, 6.1, 4.6,
                                          3.6, 2.9, 2.4, 2.0, 1.8, 1.6, 1.5, 1.6, 1.6,  1.7, 1.7, 1.7, 1.6, 1.4};
        const std::vector<double> late = {5.1, 0.7, 0.2, 0.7, 1.7, 5.0, 6.8, 7.9, 9.0, 8.9, 10.4,
                                          9.4, 1.8, 1.5, 1.6, 1.7, 2.0, 2.3, 2.6, 2.8, 2.9, 3.0};
        Echo e;
        echo::Rules r;
        r.life = 60;
        Play(e, r, Measured(down), 35);
        Check(e.Describe().find("; frozen at 31 on frame 22 (stopped) |") != std::string::npos,
              "a down step: followed to its end, frozen on frame 22 once the fighter stands | " + e.Describe());
        Play(e, r, Measured(late), 24);
        Check(!e.Frozen() && e.Describe().find("; never frozen |") != std::string::npos,
              "a tap at the end of another move: followed all along, the slower frames too | " + e.Describe());
        // A pause of 4 still frames right after the first frame (a tap at the end of another move): no stop before
        // frame 10, it waits for the step.
        const std::vector<double> paused = {5.1, 0.2, 0.2, 0.2, 0.2, 1.7, 5.0, 6.8, 7.9, 9.0, 8.9, 10.4, 9.4};
        Play(e, r, Measured(paused), 14);
        Check(!e.Frozen(), "a pause before frame 10: not the end of the step | " + e.Describe());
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
        for (int k = 0; k < 14; ++k) e.Feed(Sidestep(k), kNothingAwaits);
        e.Stepped();
        const echo::Step next = e.Feed(Sidestep(14), kNothingAwaits);
        Check(next.write == echo::Written(14, 8) && e.Describe().find("steps at 0 14,") != std::string::npos,
              "a step at frame 14: the echo goes on | " + e.Describe());
    }
    {
        // A new echo (once the last one is over): the copy shown goes, the new echo starts from the fighter as it is.
        Echo e;
        echo::Rules r;
        Play(e, r, Sidestep, 15);
        const int shown = e.Showing();
        e.Start(r);
        const int none = e.Showing();
        const echo::Step first = e.Feed(Sidestep(0), kNothingAwaits);
        Check(shown >= 0 && none == -1 && first.write == 0 && e.Showing() == 0 && e.Age() == 0,
              "a restart: the copy shown goes, then copy 0 is written and shown");
        e.Stop();
        Check(!e.On() && !e.Visible() && e.Showing() == -1 && e.Feed(Sidestep(1), kNothingAwaits).write == -1,
              "stopped: nothing shown, not seen (what STATS TIME counts), nothing more");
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
        // Shown from its first frame (on every step): Reveal and Withdraw change nothing, nothing awaited ends nothing.
        Echo e;
        echo::Rules r;
        e.Start(r);
        e.Feed(Sidestep(0), kNothingAwaits);
        Check(e.Visible() && e.RevealedAt() == 0 && !e.Reveal() && !e.Withdraw() && e.Visible() &&
                  !e.Feed(Sidestep(1), kNothingAwaits).over,
              "on every step: shown from frame 0, a reveal or a withdrawal changes nothing");
    }
    {
        // Hidden until an evade: the ring goes on unseen; revealed at frame 12, it shows frame 4 (8 frames ago) at
        // once, then as it goes on (nothing awaits it any more, shown it goes on); its life of 40 counts from frame
        // 13, the first fed after the reveal: whole to frame 33, half at 43, over at 53.
        Echo e;
        echo::Rules r;
        r.hidden = true;
        Ring ring;
        e.Start(r);
        bool unseen = true;
        for (int k = 0; k <= 12; ++k) {
            ring.Apply(e, e.Feed(Sidestep(k), true), k);
            unseen = unseen && ring.visible == -1 && e.Fade() == 1.0F;
        }
        const bool revealed = e.Reveal();
        ring.Sync(e);
        Check(unseen && ring.ok && revealed && e.Showing() == echo::Written(4, 8) && ring.visible == 4 &&
                  e.RevealedAt() == 13,
              "hidden, the ring goes on unseen; revealed at frame 12, it shows frame 4 at once");
        float whole = 0, half = 0;
        int overAt = -1;
        bool late = true, dropped = false;
        for (int k = 13; k < 80 && overAt < 0; ++k) {
            const echo::Step st = e.Feed(Sidestep(k), false);
            ring.Apply(e, st, k);
            if (k < 23) late = late && ring.visible == k - 8;
            if (k == 33) whole = e.Fade();
            if (k == 43) half = e.Fade();
            if (st.over) overAt = k;
            dropped = dropped || st.dropped;
        }
        Check(ring.ok && late && whole == 1.0F && half == 0.5F && overAt == 53 && !dropped && ring.visible == -1,
              "its life counts from the reveal: whole to frame 33, half at 43, over at 53 | " + e.Describe());
        Check(e.Describe().find(" frame(s), shown from 13 (") != std::string::npos,
              "the log says when it was first shown: " + e.Describe());
    }
    {
        // Revealed as late as seen in Practice (45 frames after the step began), ghost_delay 12: on the copy it froze
        // on, seen 40 frames all the same, whole for 20; its life counted from the step, it would be over unseen.
        Echo e;
        echo::Rules r;
        r.hidden = true;
        r.delay = 12;
        Ring ring;
        e.Start(r);
        for (int k = 0; k <= 45; ++k) ring.Apply(e, e.Feed(Sidestep(k), true), k);
        e.Reveal();
        ring.Sync(e);
        const int frozenOn = ring.visible;
        float whole = 0, half = 0;
        int overAt = -1;
        for (int k = 46; k < 120 && overAt < 0; ++k) {
            const echo::Step st = e.Feed(Sidestep(k), false);
            ring.Apply(e, st, k);
            if (k == 66) whole = e.Fade();
            if (k == 76) half = e.Fade();
            if (st.over) overAt = k;
        }
        Check(ring.ok && frozenOn == e.FrozenOn() && frozenOn >= 0 && whole == 1.0F && half == 0.5F && overAt == 86,
              "a reveal 45 frames into the step: seen 40 frames from there, on the copy it froze on | " + e.Describe());
    }
    {
        // Hidden, nothing awaits it any more (the step is over, no attack left to judge): over, never seen.
        Echo e;
        echo::Rules r;
        r.hidden = true;
        Ring ring;
        e.Start(r);
        for (int k = 0; k < 10; ++k) ring.Apply(e, e.Feed(Sidestep(k), true), k);
        const echo::Step last = e.Feed(Sidestep(10), false);
        ring.Apply(e, last, 10);
        Check(last.over && last.dropped && last.write == -1 && ring.lastShown == -1 && !e.On() &&
                  e.Describe().find(", never shown: ") != std::string::npos,
              "hidden with nothing awaiting it: dropped at frame 10, never seen | " + e.Describe());
        e.Start(r);
        e.Feed(Sidestep(0), true);
        Check(e.Showing() == -1 && e.Shown() == 0, "hidden: its first copy written, none to show");
    }
    {
        // A withdrawn reveal (its evade turned out wrong, or a rollback undid it): it fades out over 4 frames, the
        // Withdraw's pass the first (3/4, 2/4, 1/4 of its opacity), following the fighter all the while, then is
        // hidden, the ring going on; revealed again, it shows the copy of 8 frames ago for a whole life of its own.
        Echo e;
        echo::Rules r;
        r.hidden = true;
        Ring ring;
        e.Start(r);
        for (int k = 0; k <= 12; ++k) ring.Apply(e, e.Feed(Sidestep(k), true), k);
        e.Reveal();
        ring.Sync(e);
        for (int k = 13; k <= 14; ++k) ring.Apply(e, e.Feed(Sidestep(k), true), k);
        const bool withdrawn = e.Withdraw();
        ring.Sync(e);
        std::vector<float> fading = {e.Fading()};
        std::vector<int> seen = {ring.visible};
        for (int k = 15; k <= 18; ++k) {
            ring.Apply(e, e.Feed(Sidestep(k), true), k);
            fading.push_back(e.Fading());
            seen.push_back(ring.visible);
        }
        Check(withdrawn && ring.ok && fading == std::vector<float>{0.75F, 0.5F, 0.25F, 1.0F, 1.0F} &&
                  seen == std::vector<int>{6, 7, 8, -1, -1} && !e.Visible() && e.RevealedAt() == -1 && e.On(),
              "withdrawn at frame 14: fading out at 14, 15 and 16 while following the fighter, hidden at 17, the ring "
              "going on | " +
                  e.Describe());
        e.Reveal();
        ring.Sync(e);
        const int shownOn = ring.visible;
        float whole = 0, half = 0;
        int overAt = -1;
        for (int k = 19; k < 80 && overAt < 0; ++k) {
            const echo::Step st = e.Feed(Sidestep(k), false);
            ring.Apply(e, st, k);
            if (k == 39) whole = e.Fade();
            if (k == 49) half = e.Fade();
            if (st.over) overAt = k;
        }
        Check(ring.ok && shownOn == 10 && whole == 1.0F && half == 0.5F && overAt == 59 &&
                  e.Describe().find(", shown from 13, withdrawn at 14, gone at 17, shown again from 19 (") !=
                      std::string::npos,
              "revealed again after it: on frame 10 at once, for a whole life from 19 | " + e.Describe());
    }
    {
        // Each reveal holds the echo shown: a 2nd one while shown changes nothing, and once withdrawn the echo stays;
        // withdrawn in its turn, the 1st lets it fade out; revealed during the fade, it is whole again at once, its
        // life going on. A cancel of 1 frame hides it at once.
        Echo e;
        echo::Rules r;
        r.hidden = true;
        e.Start(r);
        for (int k = 0; k <= 12; ++k) e.Feed(Sidestep(k), true);
        const bool first = e.Reveal(), second = e.Reveal(), one = e.Withdraw();
        const bool kept = e.Visible() && !e.Cancelling() && e.Fading() == 1.0F;
        const bool both = e.Withdraw();
        e.Feed(Sidestep(13), true);
        const float mid = e.Fading();
        const bool back = e.Reveal();
        e.Feed(Sidestep(14), true);
        Check(
            first && !second && !one && kept && both && mid == 0.5F && back && e.Visible() && !e.Cancelling() &&
                e.Fading() == 1.0F && e.RevealedAt() == 13 &&
                e.Describe().find(", shown from 13, withdrawn at 12 (") != std::string::npos,
            "two reveals: shown until both are withdrawn; revealed at the 2nd frame of the fade: whole, its life from "
            "13 | " +
                e.Describe());
        Check(e.Withdraw() && !e.Withdraw() && e.Cancelling(),
              "withdrawn again: it fades; more often than revealed: nothing");
        r.cancel = 1;
        Echo q;
        q.Start(r);
        for (int k = 0; k <= 5; ++k) q.Feed(Sidestep(k), true);
        q.Reveal();
        const bool at = q.Withdraw() && !q.Visible() && q.Showing() == -1;
        const echo::Step last = q.Feed(Sidestep(6), false);
        Check(at && last.over && last.dropped,
              "a cancel of 1 frame: hidden at once, then dropped, nothing awaiting it");
        Echo h;  // hidden again after its fade-out: it waits as long as an evade may show it, past the life it had
        h.Start(r);
        for (int k = 0; k <= 12; ++k) h.Feed(Sidestep(k), true);
        h.Reveal();
        h.Withdraw();
        bool waits = true;
        for (int k = 13; k <= 70; ++k) waits = waits && !h.Feed(Sidestep(k), true).over;
        Check(waits && h.On() && !h.Visible() && h.RevealedAt() == -1,
              "faded out, then awaited for 58 frames: still there, unseen, as if never shown | " + h.Describe());
    }
    {
        // How the pose shown goes, frame by frame: the sidestep shown from its first frame, 8 frames late, for 40
        // frames. Frame 0 shows its first pose; until frame 8 there is no copy of 8 frames ago (waiting); frames 9 to
        // 22 show frames 1 to 14, one new pose a frame; frozen from 23 while the fighter stands (waiting).
        Echo e;
        echo::Rules r;
        r.life = 40;
        Play(e, r, Sidestep, 41);
        const echo::Cadence& c = e.Seen();
        Check(c.fresh == 15 && c.waiting == 25,
              "a sidestep: 15 new poses, 25 waiting (the first copy, then the fighter standing) | " + e.Describe());
        Check(e.Describe().find(", shown from 0 (15 new pose(s), 25 waiting): ") != std::string::npos,
              "the log says it: " + e.Describe());
        // A step slowing to 1.5 cm a frame for 5 frames (under a fifth of its fastest), then going on at 10: followed
        // all along, a new pose a frame (the rule before froze the echo, held its pose 3 frames while the fighter
        // moved, then jumped past the frames it had not copied).
        std::vector<double> slows(40, 10.0);
        for (size_t i = 10; i < 15; ++i) slows[i] = 1.5;
        Play(e, r, Measured(slows), 41);
        const echo::Cadence slow = e.Seen();
        Check(
            slow.fresh == 32 && slow.waiting == 8 && !e.Frozen(),
            "a step slowing for 5 frames: a new pose every frame once there is one of 8 frames ago | " + e.Describe());
        // Frozen where the fighter stood, it goes on at the first frame the body moves again, slowly as it may (0.6 cm
        // a frame): a new pose at every frame from there, none left out.
        std::vector<double> again(20, 6.0);
        again.resize(30, 0.0);
        again.resize(45, 0.6);
        r.life = 80;
        bool fresh = true;
        int shownBefore = -1;
        Play(e, r, Measured(again), 46, [&](int k, const Ring& g, const echo::Step&) {
            if (k >= 40) fresh = fresh && g.visible == shownBefore + 1;  // 8 frames after the movement went on at 31
            shownBefore = g.visible;
        });
        Check(fresh && e.Describe().find("follows again at 31") != std::string::npos,
              "moving again at 0.6 cm a frame: followed at once, a new pose a frame | " + e.Describe());
        // Seen in game (step 6, 2026-12-16, P1's echo revealed at frame 9 of its step, ghost_delay 12): the body went
        // on at 0.7 to 1.1 cm a frame, then stood (0.2 cm, then 0). The rule before froze the echo at frame 29 and held
        // its pose 14 frames while the fighter moved; now it follows to the stand.
        const std::vector<double> inGame = {1.7, 5.0, 6.8, 8.0, 9.0, 8.9, 10.4, 8.7, 6.7, 8.2, 6.1, 4.6, 3.6,
                                            2.9, 2.2, 1.9, 1.7, 1.7, 2.1, 2.8,  4.1, 5.2, 5.5, 5.2, 3.5, 2.0,
                                            0.8, 0.7, 0.7, 0.7, 0.7, 0.7, 0.9,  1.0, 1.1, 1.1, 1.0, 0.9, 0.9,
                                            0.9, 0.9, 0.2, 0.2, 0.2, 0.2, 0.0,  0.0, 0.0, 0.0};
        Echo g;
        r.delay = 12;
        r.hidden = true;
        g.Start(r);
        const auto at = Measured(inGame);
        for (int k = 0; k <= 9; ++k) g.Feed(at(k), true);
        g.Reveal();
        for (int k = 10; k < 50; ++k) g.Feed(at(k), false);
        Check(g.Seen().fresh == 31 && g.Seen().waiting == 9 &&
                  g.Describe().find("; frozen at 44 on frame 31 (stopped) |") != std::string::npos,
              "seen in game: a new pose at every frame from the copy of 12 frames ago until the fighter stands | " +
                  g.Describe());
    }
    {
        // The fade, and the log's line.
        Echo e;
        echo::Rules r;
        r.life = 40;
        e.Start(r);
        e.Feed(Sidestep(0), kNothingAwaits);
        float fade[40];
        fade[0] = e.Fade();
        for (int k = 1; k < 40; ++k) {
            e.Feed(Sidestep(k), kNothingAwaits);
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
