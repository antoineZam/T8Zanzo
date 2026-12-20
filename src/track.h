#pragma once
#include <atomic>
#include <cstdint>
#include <string>

#include "game.h"

// Per-frame reading of both players: move changes, 16-frame input history, rollbacks, the player data check.
namespace zanzo::track {

// Input word: low nibble = directions relative to the side the fighter faces, buttons above it.
constexpr uint32_t UP = 0x1, DOWN = 0x2, BACK = 0x4, FORWARD = 0x8, DIRECTIONS = 0xF;
// Buttons, as seen in game: 1 = 0x4000 (2026-12-14), 2 = 0x8000, 3 = 0x1000 (2026-12-09), 4 = 0x2000 (2026-12-15, a
// recording in Practice: Reina's d+4 and d/f+4 came out, a low and a mid kick).
constexpr uint32_t BUTTON_1 = 0x4000, BUTTON_2 = 0x8000, BUTTON_3 = 0x1000, BUTTON_4 = 0x2000;

// The last 16 input words, newest first.
struct History {
    uint32_t w[16] = {};
    int n = 0;
    void Push(uint32_t word);
    void DropNewest(int k);  // forgets the k newest words (frames the game plays again after a rollback)
    void Clear() { n = 0; }
};

// "df+2", "n", "b+0x40"... as probe.py shows inputs.
std::string Show(uint32_t word);

// Whether the player data read at the offsets of game::Offsets looks right (on a TEKKEN build this version was not
// made on, the offsets may have moved): the frame counter goes up by one, a new move starts at move frame 1 or 2,
// and the move frame goes up by one while the move lasts. Counted over the whole session.
struct DataCheck {
    uint64_t steps = 0, stepsByOne = 0;      // new frames after a known one; those exactly one frame later
    uint64_t changes = 0, changesFresh = 0;  // move changes; those whose move frame is 1 or 2
    uint64_t steady = 0,
             steadyCounting = 0;  // frames one frame later in the same move; those whose move frame went up by 1
};
enum class DataVerdict : uint8_t { NotYet, Good, Bad };
// NotYet until 600 steps, 20 move changes and 300 steady frames; Good when 90 % of the steps are by one, and 80 % of
// the move changes are fresh and of the steady frames counting.
DataVerdict Judge(const DataCheck& c);
std::string Describe(const DataCheck& c);

// The builds whose player data a check found right, remembered from one launch to the next (Zanzo.checked, next to
// the .asi): one line per build, "<exe stamp> <image size> <date>", the first two in hex. A build found there starts
// with the calls to the game on, as a known one does (its check is still made and logged). Pure text, no file.
// Whether `text` holds the build.
bool Checked(const std::string& text, uint32_t stamp, uint64_t size);
// `text` with the build added (last, with `date`) if it is not there; the 8 newest builds are kept.
std::string WithChecked(const std::string& text, uint32_t stamp, uint64_t size, const std::string& date);
// `text` without the build (its check found it wrong since).
std::string WithoutChecked(const std::string& text, uint32_t stamp, uint64_t size);

// Reads both players once per game frame. Used by one thread only (the game thread); stats are atomic.
// A frame counter that goes back by up to kMaxRollback frames is a rollback (the game plays those frames again, as
// in matches with rounds): only the inputs of the frames played again are forgotten. Further back, or back to frame
// 1 (the counter starting again, also seen in Practice): a new round or match, the history starts again.
constexpr uint32_t kMaxRollback = 30;
class Tracker {
   public:
    explicit Tracker(const char* tag) noexcept : tag_(tag) {}
    // Reads both players. Returns true when a new frame was seen on a side.
    bool Sample(const uintptr_t players[2], const game::Offsets& o);
    // A side's inputs, newest first, frames played again after a rollback counted once (owning thread).
    const History& Inputs(int side) const { return side_[side].hist; }
    // A side at the last Sample (owning thread): whether it showed a new frame (false: the same frame again, or it
    // could not be read), and the frame counter, move and move frame read at its newest frame. Read here once for
    // every reader of the frame.
    bool Fresh(int side) const { return side_[side].fresh; }
    uint32_t Frame(int side) const { return side_[side].frame; }
    uint32_t Move(int side) const { return side_[side].move; }
    uint32_t MoveFrame(int side) const { return side_[side].moveFrame; }
    // And, if that new frame is a rollback, how many frames the game plays again from it (it and those after it seen
    // before); 0 otherwise, a new round too.
    uint32_t Replayed(int side) const { return side_[side].replayed; }
    // Every move change in the log (as probe.py shows them), or not.
    void SetLogMoves(bool on) { logMoves_ = on; }
    // Coverage of the match that just ended (any thread); the owning thread forgets it at its next Sample.
    void LogStatsAndReset();
    // The player data check so far (any thread).
    DataCheck Check() const;

   private:
    struct Side {
        uintptr_t player = 0;
        uint32_t frame = 0, move = 0, moveFrame = 0;
        bool seen = false;
        bool fresh = false;     // a new frame at the last Sample
        uint32_t replayed = 0;  // frames played again from it (a rollback), at the last Sample
        History hist;
        uint32_t moveAt[32] = {}, frameAt[32] = {};  // the move of each recent frame (index frame % 32)
        // The match so far (several rounds): counters, and the frames spanned by the rounds before this one.
        std::atomic<uint64_t> frames{0}, skips{0}, moves{0}, rollbacks{0}, rounds{0}, spanBefore{0};
        std::atomic<uint32_t> firstFrame{0}, lastFrame{0}, maxGap{0}, maxRollback{0};
    };
    // A new round (or player): the frame counter, move and history start again; `stats` also clears the counters.
    void ResetSide(Side& s, uintptr_t player, bool stats);
    const char* tag_;
    Side side_[2];
    std::atomic<bool> resetRequested_{false}, logMoves_{true};
    std::atomic<uint64_t> steps_{0}, stepsByOne_{0}, changes_{0}, changesFresh_{0}, steady_{0}, steadyCounting_{0};
};

}  // namespace zanzo::track
