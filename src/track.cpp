#include "track.h"

#include <cstdio>
#include <cstring>

#include "log.h"
#include "mem.h"

namespace zanzo::track {

void History::Push(uint32_t word) {
    memmove(w + 1, w, sizeof w - sizeof *w);
    w[0] = word;
    if (n < 16) ++n;
}

void History::DropNewest(int k) {
    if (k >= n) {
        n = 0;
        return;
    }
    memmove(w, w + k, (16 - k) * sizeof *w);
    n -= k;
}

uint32_t PerfectInput(const History& h, uint32_t button) {
    for (int i = 0; i < 6 && i + 2 < h.n; ++i) {
        uint32_t cur = h.w[i];
        if (!(cur & button)) continue;
        uint32_t prev = h.w[i + 1];
        uint32_t pressed = cur & ~prev & button;
        if (!pressed) continue;  // held since before: look at an older frame
        uint32_t d0 = cur & DIRECTIONS, d1 = prev & DIRECTIONS, d2 = h.w[i + 2] & DIRECTIONS;
        uint32_t first = d0 == (DOWN | FORWARD) ? FORWARD : d0 == (DOWN | BACK) ? BACK : 0;
        return first && !(d1 & ~DOWN) && d2 == first ? pressed : 0;
    }
    return 0;
}

std::string Show(uint32_t word) {
    std::string out;
    uint32_t d = word & DIRECTIONS;
    if (d & UP) out += 'u';
    if (d & DOWN) out += 'd';
    if (d & BACK) out += 'b';
    if (d & FORWARD) out += 'f';
    if (out.empty()) out = "n";
    uint32_t rest = word & ~DIRECTIONS;
    if (rest & BUTTON_2) out += "+2", rest &= ~BUTTON_2;
    if (rest & BUTTON_3) out += "+3", rest &= ~BUTTON_3;
    if (rest) {
        char b[16];
        snprintf(b, sizeof b, "+%#x", rest);
        out += b;
    }
    return out;
}

DataVerdict Judge(const DataCheck& c) {
    if (c.steps < 600 || c.changes < 20 || c.steady < 300) return DataVerdict::NotYet;
    bool good = c.stepsByOne * 10 >= c.steps * 9 && c.changesFresh * 10 >= c.changes * 8 &&
                c.steadyCounting * 10 >= c.steady * 8;
    return good ? DataVerdict::Good : DataVerdict::Bad;
}

std::string Describe(const DataCheck& c) {
    auto pct = [](uint64_t a, uint64_t b) { return b ? 100.0 * a / b : 0.0; };
    char b[200];
    snprintf(b, sizeof b, "frame +1 on %.1f%% of %llu steps, move frame 1-2 on %.1f%% of %llu move changes, "
             "move frame +1 on %.1f%% of %llu frames in a move", pct(c.stepsByOne, c.steps),
             static_cast<unsigned long long>(c.steps), pct(c.changesFresh, c.changes),
             static_cast<unsigned long long>(c.changes), pct(c.steadyCounting, c.steady),
             static_cast<unsigned long long>(c.steady));
    return b;
}

DataCheck Tracker::Check() const {
    DataCheck c;
    c.steps = steps_, c.stepsByOne = stepsByOne_, c.changes = changes_, c.changesFresh = changesFresh_;
    c.steady = steady_, c.steadyCounting = steadyCounting_;
    return c;
}

void Tracker::ResetSide(Side& s, uintptr_t player, bool stats) {
    if (stats) {
        s.frames = s.skips = s.moves = s.rollbacks = s.rounds = s.spanBefore = 0;
        s.maxGap = s.maxRollback = 0;
    } else if (s.seen) {  // a new round: what the last one spanned stays in the match's count
        uint32_t first = s.firstFrame, last = s.lastFrame;
        if (last >= first && first) s.spanBefore += uint64_t(last) - first + 1;
        ++s.rounds;
    }
    s.firstFrame = s.lastFrame = 0;
    s.player = player;
    s.frame = s.move = s.moveFrame = 0;
    s.seen = false;
    s.hist.Clear();
    memset(s.frameAt, 0, sizeof s.frameAt);
}

bool Tracker::Sample(const uintptr_t players[2], const game::Offsets& o) {
    bool any = false;
    if (resetRequested_.exchange(false))
        for (Side& s : side_) ResetSide(s, 0, true);
    for (int side = 0; side < 2; ++side) {
        Side& s = side_[side];
        uintptr_t p = players[side];
        if (p != s.player) ResetSide(s, p, false);
        uint32_t frame, move, input, moveFrame = 0;
        if (!Rd(p + o.frame, frame) || !Rd(p + o.move, move) || !Rd(p + o.input, input) || frame == 0) continue;
        Rd(p + o.moveFrame, moveFrame);
        if (s.seen && frame == s.frame) continue;
        if (s.seen && frame < s.frame) {
            uint32_t back = s.frame - frame;
            if (back <= kMaxRollback && frame > 1) {  // back to frame 1: the counter starts again (new round)
                // Rollback: the game plays frames `frame`.. again. Forget only those inputs, keep the older ones.
                s.hist.DropNewest(static_cast<int>(back) + 1);
                ++s.rollbacks;
                if (back > s.maxRollback) s.maxRollback = back;
                if (s.rollbacks <= 5)
                    Log("ROLLBACK P%d frame %u -> %u: the game plays %u frame(s) again (inputs kept before them)",
                        side + 1, s.frame, frame, back + 1);
                s.frame = frame - 1;  // this frame then counts as the next one
                uint32_t prev = (frame - 1) % 32;
                if (s.frameAt[prev] == frame - 1) s.move = s.moveAt[prev];  // the move before the frames played again
            } else {
                ResetSide(s, p, false);  // far back: a new round or match
            }
        }
        uint32_t gap = s.seen ? frame - s.frame : 1;
        if (gap > 1) {
            ++s.skips;
            if (gap > s.maxGap) s.maxGap = gap;
        }
        if (s.seen) {  // the player data check
            ++steps_;
            if (gap == 1) stepsByOne_ += 1;
            if (move != s.move) {
                ++changes_;
                if (moveFrame == 1 || moveFrame == 2) changesFresh_ += 1;
            } else if (gap == 1) {
                ++steady_;
                if (moveFrame == s.moveFrame + 1) steadyCounting_ += 1;
            }
        }
        s.hist.Push(input);
        ++s.frames;
        if (!s.firstFrame) s.firstFrame = frame;
        s.lastFrame = frame;
        bool changed = s.seen && move != s.move;
        uint32_t from = s.move;
        s.frame = frame;
        s.move = move;
        s.moveFrame = moveFrame;
        s.moveAt[frame % 32] = move;
        s.frameAt[frame % 32] = frame;
        s.seen = true;
        any = true;
        if (changed) {
            ++s.moves;
            if (logMoves_) {
                uint32_t p2 = PerfectInput(s.hist, BUTTON_2), p3 = PerfectInput(s.hist, BUTTON_3);
                std::string inputs;
                for (int i = 0; i < 6 && i < s.hist.n; ++i) inputs += (i ? " " : "") + Show(s.hist.w[i]);
                char flags[32] = "";
                if (p2 || p3) snprintf(flags, sizeof flags, "  perfect:%s%s", p2 ? "2" : "", p3 ? "3" : "");
                Log("%s P%d frame %-8u %5u -> %-5u%-14s%s | inputs, newest first: %s", tag_, side + 1, frame, from, move,
                    flags, gap > 1 ? " (frames skipped)" : "", inputs.c_str());
            }
            if (onMove_) onMove_(side, frame, from, move, s.hist);
        }
        if (onFrame_) onFrame_(side, frame, move);
    }
    return any;
}

void Tracker::LogStatsAndReset() {
    for (int side = 0; side < 2; ++side) {
        Side& s = side_[side];
        uint64_t frames = s.frames;
        if (frames) {
            uint32_t first = s.firstFrame, last = s.lastFrame;
            uint64_t span = s.spanBefore + (last >= first && first ? uint64_t(last) - first + 1 : 0);
            Log("STATS %s P%d frames_seen=%llu of %llu (%.2f%%) in %llu round(s), gaps=%llu max_gap=%u, "
                "move_changes=%llu, rollbacks=%llu max_rollback=%u",
                tag_, side + 1, static_cast<unsigned long long>(frames), static_cast<unsigned long long>(span),
                span ? 100.0 * frames / span : 0.0, static_cast<unsigned long long>(s.rounds.load() + 1),
                static_cast<unsigned long long>(s.skips.load()), s.maxGap.load(),
                static_cast<unsigned long long>(s.moves.load()), static_cast<unsigned long long>(s.rollbacks.load()),
                s.maxRollback.load());
        } else {
            Log("STATS %s P%d no frame seen", tag_, side + 1);
        }
    }
    resetRequested_ = true;
}

}  // namespace zanzo::track
