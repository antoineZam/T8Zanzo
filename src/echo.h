#pragma once
#include <cstdint>
#include <string>

// The delayed echo: on a sidestep tap, one copy of the fighter replays its pose and its place `delay` frames late
// while the step lasts, then stays on the last pose it replayed and fades out there. It never catches up with the
// fighter standing still. Pure logic, no Windows and no game: which copy of a ring to write and which to show at each
// frame, and when the step ends. Its tests run outside the game, on Linux too.
//
// The ring: a copy can only take the fighter's pose of the moment (CopyPoseFromSkeletalComponent), so the pose of
// `delay` frames ago is a copy written then. With delay + 1 copies, at frame k of the echo (0 = the tap's frame) copy
// k % (delay + 1) takes the fighter as it is, and the one written at frame k - delay is shown (before that, the one
// written at the tap). The copy shown at frame k - 1 is the one written at frame k: it is hidden first.
//
// The step's end, without the player data's state (J3): the fighter's body moves no more. Once a frame has moved it
// at least Rules::moving, a frame moving it less than Rules::stillRatio of the fastest frame so far is still, and
// Rules::stillFrames still frames in a row end the step (a ratio, not a distance: a slow step ends as well as a fast
// one). No frame of the step within Rules::startFrames of the tap: not a step (a crouch, a jump in place), it ends.
// The move changes are only noted, for the log: the first one after the body began to move is the other candidate.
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
    int startFrames = 15;     // no frame of the step this long after the tap: it ends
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
    // Every frame of the echo, the tap's frame first: where the fighter is now.
    Step Feed(const Sample& now);
    // Ends the echo now: the copy to hide (-1: none). What it did stays for Describe.
    int Stop();

    bool On() const { return on_; }
    bool Frozen() const { return end_ != End::None; }
    End Ended() const { return end_; }
    int Age() const { return k_; }              // the frame last fed, 0 = the tap's; -1 before
    int FrozenOn() const { return frozenOn_; }  // the frame whose copy it froze on, -1: not frozen
    int Shown() const { return shown_; }        // the copy shown, -1: none
    const Rules& RulesInForce() const { return rules_; }
    // What is left of the opacity at this frame: 1 at the tap's frame, down to 0 when the time is up.
    float Fade() const;
    // For the log (GHOST_ECHO): "delay 8, life 40, 40 frame(s): tap in move 32769, moves 99@1 2258@5; moving from 3
    // (fastest 6.2, 92.4 in all), still from 21 -> frozen at 23 on frame 14 (stopped) | first move change once
    // moving: 41 | per frame: 0 0 0.4 4.1 ...".
    std::string Describe() const;

   private:
    static constexpr int kKept = 64;  // frames whose movement the log shows
    static constexpr int kMoves = 8;  // move changes the log shows

    Rules rules_;
    bool on_ = false;
    End end_ = End::None;
    int k_ = -1, shown_ = -1, frozenAt_ = -1, frozenOn_ = -1;
    Sample last_;
    double fastest_ = 0, travelled_ = 0;
    int movingFrom_ = -1, stillFrom_ = -1, stillRun_ = 0;
    int moveOnceMoving_ = -1;  // the first move change after the body began to move (the other candidate)
    uint32_t tapMove_ = 0;
    float moved_[kKept] = {};  // how far each frame moved the body
    int moveAt_[kMoves] = {}, moves_ = 0;
    uint32_t moveTo_[kMoves] = {};
};

}  // namespace zanzo::echo
