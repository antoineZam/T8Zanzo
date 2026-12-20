#include "track.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "format.h"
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

std::string Show(uint32_t word) {
    std::string out;
    uint32_t d = word & DIRECTIONS;
    if (d & UP) out += 'u';
    if (d & DOWN) out += 'd';
    if (d & BACK) out += 'b';
    if (d & FORWARD) out += 'f';
    if (out.empty()) out = "n";
    uint32_t rest = word & ~DIRECTIONS;
    if (rest & BUTTON_1) out += "+1", rest &= ~BUTTON_1;
    if (rest & BUTTON_2) out += "+2", rest &= ~BUTTON_2;
    if (rest & BUTTON_3) out += "+3", rest &= ~BUTTON_3;
    if (rest & BUTTON_4) out += "+4", rest &= ~BUTTON_4;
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
    auto pct = [](uint64_t a, uint64_t b) { return b ? 100.0 * static_cast<double>(a) / static_cast<double>(b) : 0.0; };
    char b[200];
    snprintf(b, sizeof b,
             "frame +1 on %.1f%% of %llu steps, move frame 1-2 on %.1f%% of %llu move changes, "
             "move frame +1 on %.1f%% of %llu frames in a move",
             pct(c.stepsByOne, c.steps), Ull(c.steps), pct(c.changesFresh, c.changes), Ull(c.changes),
             pct(c.steadyCounting, c.steady), Ull(c.steady));
    return b;
}

namespace {

// The lines of `text` that name a build ("<stamp> <size> ..."), each with the build it names.
struct CheckedLine {
    std::string text;
    uint32_t stamp = 0;
    uint64_t size = 0;
};
std::vector<CheckedLine> CheckedLines(const std::string& text) {
    std::vector<CheckedLine> out;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const char* p = line.c_str();
        char* end1 = nullptr;
        char* end2 = nullptr;
        const unsigned long long stamp = strtoull(p, &end1, 16);
        if (end1 == p || *end1 != ' ' || stamp > UINT32_MAX) continue;
        const unsigned long long size = strtoull(end1, &end2, 16);
        if (end2 == end1 || (*end2 != ' ' && *end2 != 0) || !size) continue;
        out.push_back({.text = line, .stamp = static_cast<uint32_t>(stamp), .size = size});
    }
    return out;
}

std::string Joined(const std::vector<CheckedLine>& lines) {
    std::string out;
    for (const CheckedLine& l : lines) out += l.text + "\n";
    return out;
}

}  // namespace

bool Checked(const std::string& text, uint32_t stamp, uint64_t size) {
    for (const CheckedLine& l : CheckedLines(text))
        if (l.stamp == stamp && l.size == size) return true;
    return false;
}

std::string WithChecked(const std::string& text, uint32_t stamp, uint64_t size, const std::string& date) {
    std::vector<CheckedLine> lines = CheckedLines(text);
    for (const CheckedLine& l : lines)
        if (l.stamp == stamp && l.size == size) return Joined(lines);
    char b[64];
    snprintf(b, sizeof b, "%#x %#llx ", stamp, static_cast<unsigned long long>(size));
    lines.push_back({.text = b + date, .stamp = stamp, .size = size});
    constexpr size_t kKept = 8;
    if (lines.size() > kKept) lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(kKept));
    return Joined(lines);
}

std::string WithoutChecked(const std::string& text, uint32_t stamp, uint64_t size) {
    std::vector<CheckedLine> lines = CheckedLines(text);
    std::erase_if(lines, [&](const CheckedLine& l) { return l.stamp == stamp && l.size == size; });
    return Joined(lines);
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
        s.fresh = false;
        s.replayed = 0;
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
                s.replayed = back + 1;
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
        s.seen = s.fresh = true;
        any = true;
        if (changed) {
            ++s.moves;
            if (logMoves_ && LogIsOn()) {
                std::string inputs;
                for (int i = 0; i < 6 && i < s.hist.n; ++i) inputs += (i ? " " : "") + Show(s.hist.w[i]);
                Log("%s P%d frame %-8u %5u -> %-5u%s | inputs, newest first: %s", tag_, side + 1, frame, from, move,
                    gap > 1 ? " (frames skipped)" : "", inputs.c_str());
            }
        }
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
                tag_, side + 1, Ull(frames), Ull(span),
                span ? 100.0 * static_cast<double>(frames) / static_cast<double>(span) : 0.0, Ull(s.rounds.load() + 1),
                Ull(s.skips.load()), s.maxGap.load(), Ull(s.moves.load()), Ull(s.rollbacks.load()),
                s.maxRollback.load());
        } else {
            Log("STATS %s P%d no frame seen", tag_, side + 1);
        }
    }
    resetRequested_ = true;
}

}  // namespace zanzo::track
