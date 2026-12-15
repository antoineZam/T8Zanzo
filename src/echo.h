#pragma once
#include <cstdint>
#include <string>

// The delayed echo: on a sidestep tap, one copy of the fighter replays its pose and its place `delay` frames late,
// for ghost_frames, fading. When the fighter's body stops moving, the echo stays on the last pose it replayed: it never
// catches up with the fighter standing still. When the body moves again (another step, a dash, a move), the echo goes
// on from where it stopped, `delay` frames behind that movement: its own time stood still while it was frozen, so it
// does not jump, and the frames where the fighter stood still are left out. A new tap during an echo does not start
// another one: the echo follows that step too. Pure logic, no Windows and no game: which copy of a ring to write and
// which to show at each frame, when to freeze and when to go on. Its tests run outside the game, on Linux too.
//
// The ring: a copy can only take the fighter's pose of the moment (CopyPoseFromSkeletalComponent), so the pose of
// `delay` frames ago is a copy written then. With delay + 1 copies, at the echo's v-th frame of following (0 = the
// tap's frame) copy v % (delay + 1) takes the fighter as it is, and the one written at its frame v - delay is shown
// (before that, the one written at the tap). The copy shown at frame v - 1 is the one written at frame v: it is hidden
// first. Frozen frames write nothing and do not count.
//
// Frozen, without the player data's state (J3): the fighter's body moves no more. Once a frame has moved it at least
// Rules::moving, a frame moving it less than Rules::stillRatio of the fastest frame of the movement is still, and
// Rules::stillFrames still frames in a row freeze the echo (a ratio, not a distance: a slow step stops as well as a
// fast one), not before Rules::minFrames: a tap at the end of another move sees that move's last frames, then a pause
// before the step's own (seen in game, 2026-12-15). No movement within Rules::startFrames of the tap (a crouch, a jump
// in place): frozen too. Frozen, a frame that is not still again (at least Rules::moving, and not under the ratio of
// the movement before) starts a new movement: the echo follows it. The move changes are only noted, for the log: in
// game the first one comes in the middle of the step (Reina: 99 then 2258, 1488 then 2264), no use to tell its end.
namespace zanzo::echo {

constexpr int kMaxDelay = 30;  // ghost_delay's upper bound: a ring of 31 copies a side

constexpr int Slots(int delay) { return delay + 1; }
// The copy written at frame k of an echo.
constexpr int Written(int k, int delay) { return k % Slots(delay); }
// The frame whose copy is shown at frame k: k - delay, the tap's frame before that.
constexpr int ShownFrame(int k, int delay) { return k < delay ? 0 : k - delay; }
// The copy shown at frame k.
constexpr int Shown(int k, int delay) { return Written(ShownFrame(k, delay), delay); }

// The fighter at one frame: where its body is (world units: cm) and its move.
struct Sample {
    double x = 0, y = 0, z = 0;
    uint32_t move = 0;
};

struct Rules {
    int delay = 8;            // frames the echo is behind the fighter (ghost_delay), 1 to kMaxDelay
    int life = 40;            // frames from the tap to the echo's end (ghost_frames)
    double moving = 0.5;      // a frame that moves the body this far or more is a frame of the step
    double stillRatio = 0.2;  // once it moved: a frame moving it less than this share of the fastest one is still
    int stillFrames = 3;      // that many still frames in a row end the step
    int minFrames = 10;       // ... from this frame on (in game, Reina's steps stop moving at frames 16 to 26)
    int startFrames = 15;     // no movement this long after the tap: frozen
};

enum class End : uint8_t { None, Stopped, NeverMoved };

// What to do with the ring at one frame.
struct Step {
    int hide = -1;      // the copy to hide (shown until now), -1: none
    int write = -1;     // the copy that takes the fighter as it is now, -1: none (frozen)
    int show = -1;      // the copy to show, -1: no change
    bool over = false;  // the echo's time is up: `hide` was its last copy
};

class Echo {
   public:
    // A tap: a new echo. A running one ends: its copy shown is returned, to hide (-1: none).
    int Start(const Rules& rules);
    // Another tap during the echo: it goes on (noted for the log).
    void Tapped();
    // Every frame of the echo, the tap's frame first: where the fighter is now.
    Step Feed(const Sample& now);
    // Ends the echo now: the copy to hide (-1: none). What it did stays for Describe.
    int Stop();

    bool On() const { return on_; }
    bool Frozen() const { return end_ != End::None; }
    End Ended() const { return end_; }          // why it is frozen now (None: it follows)
    int Age() const { return k_; }              // the frame last fed, 0 = the tap's; -1 before
    int Followed() const { return v_; }         // frames it followed (wrote a copy), 0 = the tap's; -1 before
    int FrozenOn() const { return frozenOn_; }  // the frame whose copy it last froze on, -1: never frozen
    int Shown() const { return shown_; }        // the copy shown, -1: none
    const Rules& RulesInForce() const { return rules_; }
    // What is left of the opacity at this frame: 1 for the first half of its life (the user's choice, 2026-12-15:
    // shown whole, then a gradual fade), then down in a straight line to 0 when the time is up.
    float Fade() const;
    // For the log (GHOST_ECHO): "delay 8, life 60, 61 frame(s): taps at 0 14, tap in move 32769, moves 99@1 2258@5
    // 1462@30; moving from 2 (98.0 in all); frozen at 23 on frame 14 (stopped), follows again at 31, frozen at 44 on
    // frame 35 (stopped) | per frame: 0.0 2.6 ...".
    std::string Describe() const;

   private:
    static constexpr int kKept = 64;  // frames whose movement the log shows
    static constexpr int kNoted = 8;  // taps, move changes, freezes the log shows

    Rules rules_;
    bool on_ = false;
    End end_ = End::None;
    int k_ = -1, v_ = -1, shown_ = -1, frozenOn_ = -1;
    int writtenAt_[kMaxDelay + 1] = {};  // the frame each copy took the fighter at (for the log)
    Sample last_;
    double fastest_ = 0, travelled_ = 0;  // fastest: the frame that moved the body most in this movement
    int movingFrom_ = -1, stepFrom_ = -1, stillRun_ = 0;  // stepFrom: this movement's first frame, -1 before one
    uint32_t tapMove_ = 0;
    float moved_[kKept] = {};  // how far each frame moved the body
    int tapAt_[kNoted] = {}, taps_ = 0;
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
