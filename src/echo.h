#pragma once
#include <cstdint>
#include <string>

// The delayed echo: when the fighter's step begins, one copy of the fighter replays its pose and its place `delay`
// frames late, for ghost_frames, fading. When the fighter's body stops moving, the echo stays on the last pose it
// replayed: it never catches up with the fighter standing still. When the body moves again (another step, a dash, a
// move), the echo goes on from where it stopped, `delay` frames behind that movement: its own time stood still while it
// was frozen, so it does not jump, and the frames where the fighter stood still are left out. A new step during an echo
// does not start another one: the echo follows that step too. Pure logic, no Windows and no game: which copy of a ring
// to write and which to show at each frame, when to freeze and when to go on, when it is seen. Its tests run outside
// the game, on Linux too.
//
// Seen (detection step 6): an echo may start hidden, and follow the fighter all the same, copies written, none shown.
// Reveal shows it (the evade rule said the fighter evaded an attack): the copy of `delay` frames ago at once, then as
// it goes on. Its life counts from the reveal, so a late one is seen whole as long as an early one: in Practice on
// 2026-12-16 the verdicts that would reveal it came 8 to 45 frames after the step began (median 14, 2 of 75 past 20,
// the middle of a 40-frame life, 1 past 40). A hidden echo nothing awaits any more (the step is over and no attack on
// the fighter is left to judge) is dropped. Withdraw takes a reveal back (its evade turned out wrong, or a rollback
// undid it): once no reveal is left to show it, it fades out over Rules::cancel frames, then is hidden again, following
// the fighter unseen as before; a Reveal during the fade brings it back whole, its life going on; a Reveal after it
// shows it for a whole life, as if it had never been seen.
//
// The ring: a copy can only take the fighter's pose of the moment (CopyPoseFromSkeletalComponent), so the pose of
// `delay` frames ago is a copy written then. With delay + 1 copies, at the echo's v-th frame of following (0 = its
// first frame) copy v % (delay + 1) takes the fighter as it is, and the one written at its frame v - delay is shown
// (before that, the one written at its first frame). The copy shown at frame v - 1 is the one written at frame v: it is
// hidden first. Frozen frames write nothing and do not count.
//
// Frozen: the fighter's body moves no more. The step state cannot say when: it lasts ~40 frames, and the body stops 10
// to 58 frames after it began (median 17, 71 steps seen in game on 2026-12-15); nor can the moves, which change in the
// middle of the step or long after it. A frame moving the body less than Rules::moving is still. Once a frame has moved
// it at least that much, Rules::stillFrames still frames in a row freeze the echo, not before Rules::minFrames (set
// when an up or down tap started the echo: a tap at the end of another move saw that move's last frames, then a pause
// before the step's own). No movement within Rules::startFrames of its first frame: frozen too. Frozen, the first frame
// moving the body again starts a new movement: the echo follows it. So the frames left out are frames where the fighter
// stood still, and while the fighter moves the echo shows a new pose at every frame, the game's 60 a second: it holds
// no pose and jumps over none. Until the reactivity work (2026-12-16), a frame under a fifth of the movement's fastest
// was still too, so that a slow step would stop as a fast one: the echo froze when the fighter slowed (the end of a
// step, a sidewalk after it, at 1.5 to 2 cm a frame), held its pose while the fighter went on, then followed again past
// the frames it had not copied. In the Practice logs of 2026-12-16 (step 5, every step's echo shown), 257 of its 502
// freezes went on again, 1,149 frames were held while the fighter moved at least 0.5 cm, and the jumps on going on were
// 4.7 cm in median, 128 over 5 cm, up to 65; replayed on the same frames, this rule holds none and jumps 1.4 cm at
// most. Its echo goes further along the fighter's way before it waits (60 cm in median), and waits in fewer of them
// (179 of 551 within the frames logged). The move changes are only noted, for the log.
namespace zanzo::echo {

constexpr int kMaxDelay = 30;  // ghost_delay's upper bound: a ring of 31 copies a side

constexpr int Slots(int delay) { return delay + 1; }
// The copy written at frame k of an echo.
constexpr int Written(int k, int delay) { return k % Slots(delay); }
// The frame whose copy is shown at frame k: k - delay, the first frame before that.
constexpr int ShownFrame(int k, int delay) { return k < delay ? 0 : k - delay; }
// The copy shown at frame k.
constexpr int Shown(int k, int delay) { return Written(ShownFrame(k, delay), delay); }

// The fighter at one frame: where its body is (world units: cm) and its move.
struct Sample {
    double x = 0, y = 0, z = 0;
    uint32_t move = 0;
};

struct Rules {
    int delay = 8;         // frames the echo is behind the fighter (ghost_delay), 1 to kMaxDelay
    int life = 40;         // frames from the first frame it is shown to its end (ghost_frames)
    bool hidden = false;   // it starts hidden, until Reveal (only on an evade); else shown from its first frame
    double moving = 0.5;   // a frame moving the body this far or more is one of a movement; less, a still one
    int stillFrames = 3;   // that many still frames in a row end the movement
    int minFrames = 10;    // ... from this frame on (in game, a step's body stops 10 frames into it or later)
    int startFrames = 15;  // no movement this long after the first frame: frozen
    // Frames a withdrawn echo fades out over (Withdraw), its pass the first (3/4, 2/4, 1/4 of its opacity for 4, then
    // hidden): a quick fade, not a cut, and as long as an online rollback (1 to 4 frames), so that a replay that gives
    // the evade again shows it back before it is gone. 1: hidden at once.
    int cancel = 4;
};

enum class End : uint8_t { None, Stopped, NeverMoved };

// How the pose shown went while the echo was seen, a frame fed at a time (the frame of its reveal not counted): a new
// pose, the next frame the fighter was copied at, or the same one while it waits (the fighter stands still, or there
// is no copy of `delay` frames ago yet: it shows the step's first pose). Frozen only while the fighter stands, it never
// holds a pose while the fighter moves, nor jumps over frames where it moved: until the reactivity work (2026-12-16),
// it did both (counted then as held and skipped frames; the numbers: Frozen, above).
struct Cadence {
    int fresh = 0, waiting = 0;
};

// What to do with the ring at one frame, besides showing the copy Showing() says.
struct Step {
    // The copy that takes the fighter as it is now, -1: none (frozen). Not the one to show after it, but at the echo's
    // first frame (its first copy, shown once written); often the one shown before it, which the game hides first.
    int write = -1;
    bool over = false;     // the echo is over (its time is up, or it was dropped hidden)
    bool dropped = false;  // over hidden, nothing awaiting it (no evade): never seen, or hidden again
};

// The echo says which copy is to be seen after each call (Showing): the game shows that one and hides the one it
// showed once all of a pass's calls are made, so the pose on screen changes once a frame at most (a reveal and the
// frame fed at the same pass: once, not shown then hidden at once).
class Echo {
   public:
    // A step begins: a new echo (a running one ends).
    void Start(const Rules& rules);
    // Another step during the echo: it goes on (noted for the log).
    void Stepped();
    // Every frame of the echo, its first frame first: where the fighter is now, and whether anything awaits it (an
    // evade that may still show it: the fighter's step goes on, or an attack on it is still to be judged). Hidden with
    // nothing awaiting it, it is over.
    Step Feed(const Sample& now, bool awaited);
    // Shows a hidden echo now, on the copy of `delay` frames ago (from the first frame fed if none is written yet). Its
    // life counts from the next frame fed (from the first Reveal since it was last hidden). True if this reveal shows
    // it, or keeps it shown (it was fading out after a Withdraw: whole again, its life going on); an echo already shown
    // by another reveal stays as it is. Each reveal holds it shown until it is withdrawn; nothing for an echo shown
    // from its first frame (Rules::hidden false).
    bool Reveal();
    // A Reveal taken back (its evade turned out wrong, or a rollback undid it): true if no other reveal holds the echo
    // shown, which fades out now over Rules::cancel frames, then is hidden (Fading). Its life goes on while it fades.
    bool Withdraw();
    // Ends the echo now. What it did stays for Describe.
    void Stop();

    bool On() const { return on_; }
    bool Visible() const { return visible_; }  // fading out after a Withdraw too
    bool Cancelling() const { return cancelStep_ > 0; }
    int Showing() const { return visible_ ? shown_ : -1; }  // the copy to be seen now, -1: none
    int RevealedAt() const { return revealedAt_; }          // the frame its life counts from, -1: not shown
    int ShownFrom() const { return shownFrom_; }            // the frame it was first shown at, -1: never
    bool Frozen() const { return end_ != End::None; }
    End Ended() const { return end_; }             // why it is frozen now (None: it follows)
    int Age() const { return k_; }                 // the frame last fed, 0 = its first; -1 before
    int Followed() const { return v_; }            // frames it followed (wrote a copy), 0 = its first; -1 before
    int FrozenOn() const { return frozenOn_; }     // the frame whose copy it last froze on, -1: never frozen
    int Shown() const { return shown_; }           // the copy shown (hidden: that would be), -1: none
    const Cadence& Seen() const { return seen_; }  // how its pose went while seen
    const Rules& RulesInForce() const { return rules_; }
    // What is left of the opacity at this frame: 1 for the first half of its life (the user's choice, 2026-12-15:
    // shown whole, then a gradual fade), then down in a straight line to 0 when the time is up; 1 before it is shown.
    float Fade() const;
    // And what a Withdraw leaves of it while it fades out: 1 - n / Rules::cancel at its n-th frame; 1 otherwise.
    float Fading() const;
    // For the log (GHOST_ECHO): "delay 8, life 80, 81 frame(s), shown from 0 (60 new pose(s), 20 waiting): steps at 0
    // 45, first move 2258, moves 32769@36 2264@45; moving from 1 (182.0 in all); frozen at 19 on frame 10 (stopped),
    // follows again at 45, frozen at 63 on frame 54 (stopped) | per frame: 4.6 6.5 ..." ("never shown"; "shown from 13,
    // withdrawn at 15, gone at 18 (...)"; "shown from 13, ..., shown again from 30 (...)").
    std::string Describe() const;

   private:
    static constexpr int kKept = 64;  // frames whose movement the log shows
    static constexpr int kNoted = 8;  // steps, move changes, freezes the log shows

    void Follow(double moved, Step& out);  // Feed once the echo goes on: frozen, or the ring's next copy
    void Count(int before);                // Feed's frame in seen_, `before` the copy shown before it
    void FadeOut();                        // a frame of the fade-out after a Withdraw: hidden at its last

    Rules rules_;
    bool on_ = false;
    bool visible_ = false;
    int reveals_ = 0;     // the Reveals not withdrawn: each holds it shown
    int cancelStep_ = 0;  // the frame of its fade-out after a Withdraw, 1 at the Withdraw's; 0: not fading out
    End end_ = End::None;
    int k_ = -1, v_ = -1, shown_ = -1, frozenOn_ = -1;
    int revealedAt_ = -1, shownFrom_ = -1;
    int withdrawnAt_ = -1,
        goneAt_ = -1;                    // the last Withdraw that faded it out, and when it was then hidden (-1: never)
    int writtenAt_[kMaxDelay + 1] = {};  // the frame each copy took the fighter at (for the log)
    Cadence seen_;
    Sample last_;
    double travelled_ = 0;
    int movingFrom_ = -1, stepFrom_ = -1, stillRun_ = 0;  // stepFrom: this movement's first frame, -1 before one
    uint32_t firstMove_ = 0;
    float moved_[kKept] = {};  // how far each frame moved the body
    int stepAt_[kNoted] = {}, steps_ = 0;
    int moveAt_[kNoted] = {}, moves_ = 0;
    uint32_t moveTo_[kNoted] = {};
    struct Turn {  // a freeze (on: the frame whose copy it stays on) or a new movement followed (on = -1)
        int at = 0, on = -1;
        End why = End::None;
    };
    Turn turns_[kNoted] = {};
    int nTurns_ = 0;
};

}  // namespace zanzo::echo
