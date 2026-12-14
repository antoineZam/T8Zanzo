#pragma once
#include <atomic>
#include <cstdint>
#include <string>

#include "game.h"

// Per-frame reading of both players: move changes, 16-frame input history, the perfect-input check.
namespace zanzo::track {

// Input word: low nibble = directions relative to the side the fighter faces, buttons above it.
constexpr uint32_t UP = 0x1, DOWN = 0x2, BACK = 0x4, FORWARD = 0x8, DIRECTIONS = 0xF;
constexpr uint32_t BUTTON_2 = 0x8000, BUTTON_3 = 0x1000;

// The last 16 input words, newest first.
struct History {
    uint32_t w[16] = {};
    int n = 0;
    void Push(uint32_t word);
    void DropNewest(int k);  // forgets the k newest words (frames the game plays again after a rollback)
    void Clear() { n = 0; }
};

// The bit(s) of `button` newly pressed on a perfect electric input, else 0: within the last 6 frames, the frame N
// where the button is pressed (held on N, not on N-1) is down-forward, N-1 is neutral or down, N-2 is forward alone
// (f, n or d, df+button on three frames in a row). Same check as mishima-pewgf/probe.py perfect_input().
uint32_t PerfectInput(const History& h, uint32_t button);
// "df+2", "n", "b+0x40"... as probe.py shows inputs.
std::string Show(uint32_t word);

// Whether the player data read at the offsets of game::Offsets looks right (on a TEKKEN build this version was not
// made on, the offsets may have moved): the frame counter goes up by one, a new move starts at move frame 1 or 2,
// and the move frame goes up by one while the move lasts. Counted over the whole session.
struct DataCheck {
    uint64_t steps = 0, stepsByOne = 0;      // new frames after a known one; those exactly one frame later
    uint64_t changes = 0, changesFresh = 0;  // move changes; those whose move frame is 1 or 2
    uint64_t steady = 0, steadyCounting = 0; // frames one frame later in the same move; those whose move frame went up by 1
};
enum class DataVerdict { NotYet, Good, Bad };
// NotYet until 600 steps, 20 move changes and 300 steady frames; Good when 90 % of the steps are by one, and 80 % of
// the move changes are fresh and of the steady frames counting.
DataVerdict Judge(const DataCheck& c);
std::string Describe(const DataCheck& c);

// Called on each move change, after the frame's input word is in the history.
using MoveFn = void (*)(int side, uint32_t frame, uint32_t from, uint32_t to, const History& history);
// Called on each new frame of a side, after MoveFn when the move changed on that frame.
using FrameFn = void (*)(int side, uint32_t frame, uint32_t move);

// Reads both players once per game frame. Used by one thread only (the game thread); stats are atomic.
// A frame counter that goes back by up to kMaxRollback frames is a rollback (the game plays those frames again, as
// in matches with rounds): only the inputs of the frames played again are forgotten. Further back, or back to frame
// 1 (the counter starting again, also seen in Practice): a new round or match, the history starts again.
constexpr uint32_t kMaxRollback = 30;
class Tracker {
   public:
    explicit Tracker(const char* tag, MoveFn onMove = nullptr, FrameFn onFrame = nullptr)
        : tag_(tag), onMove_(onMove), onFrame_(onFrame) {}
    // Reads both players. Returns true when a new frame was seen on a side.
    bool Sample(const uintptr_t players[2], const game::Offsets& o);
    // Every move change in the log (as probe.py shows them), or not.
    void SetLogMoves(bool on) { logMoves_ = on; }
    // Coverage of the match that just ended (any thread); the owning thread forgets it at its next Sample.
    void LogStatsAndReset();
    uint32_t LastFrame(int side) const { return side_[side].lastFrame.load(); }
    uint64_t Frames(int side) const { return side_[side].frames.load(); }
    // The player data check so far (any thread).
    DataCheck Check() const;

   private:
    struct Side {
        uintptr_t player = 0;
        uint32_t frame = 0, move = 0, moveFrame = 0;
        bool seen = false;
        History hist;
        uint32_t moveAt[32] = {}, frameAt[32] = {};  // the move of each recent frame (index frame % 32)
        // The match so far (several rounds): counters, and the frames spanned by the rounds before this one.
        std::atomic<uint64_t> frames{0}, skips{0}, moves{0}, rollbacks{0}, rounds{0}, spanBefore{0};
        std::atomic<uint32_t> firstFrame{0}, lastFrame{0}, maxGap{0}, maxRollback{0};
    };
    // A new round (or player): the frame counter, move and history start again; `stats` also clears the counters.
    void ResetSide(Side& s, uintptr_t player, bool stats);
    const char* tag_;
    MoveFn onMove_;
    FrameFn onFrame_;
    Side side_[2];
    std::atomic<bool> resetRequested_{false}, logMoves_{true};
    std::atomic<uint64_t> steps_{0}, stepsByOne_{0}, changes_{0}, changesFresh_{0}, steady_{0}, steadyCounting_{0};
};

}  // namespace zanzo::track
