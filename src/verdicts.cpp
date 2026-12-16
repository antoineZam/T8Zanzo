#include "verdicts.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <optional>
#include <utility>

#include "evade.h"
#include "log.h"
#include "settings.h"

namespace zanzo::verdicts {

namespace {

using evade::kReasons;
constexpr const char* kSide[2] = {"P1", "P2"};

// One direction's verdicts in the match: written on the game thread, read and cleared on the watch thread when the
// match is left.
struct Counts {
    std::atomic<int> reasons[kReasons] = {}, just{0}, withdrawn{0};
    void Add(const evade::Verdict& v, int n) {
        reasons[static_cast<int>(v.reason)] += n;
        if (v.just) just += n;
    }
};
Counts g_counts[2];                 // [a]: side a attacking the other
std::atomic<uint64_t> g_frames{0};  // game frames judged

// Game thread only.
struct Judging {
    evade::Judge judges[2];     // [a]: side a attacking the other
    uintptr_t players[2] = {};  // the player structs of the frame judged last
    uint32_t replayed = 0;      // frames a rollback plays again, the most a side showed since that frame
};
Judging g;

// Both judges fed a game frame: P1 and P2 as they were at it. What they decided goes into `out`.
void JudgeFrame(const state::Fighter& one, const state::Fighter& two, Defenders& out) {
    if (one.player != g.players[0] || two.player != g.players[1]) {  // other fighters: nothing of those before
        g = Judging();
        g.players[0] = one.player;
        g.players[1] = two.player;
    }
    const settings::Settings& set = settings::Current();
    const evade::Rules rules = settings::EvadeRules(set);
    const evade::Fighter f[2] = {state::ForRule(one), state::ForRule(two)};
    for (int a = 0; a < 2; ++a) {
        evade::Judge& judge = g.judges[a];
        Defender& d = out[1 - a];
        if (g.replayed)
            if (const std::optional<evade::Verdict> w = judge.Rewind(g.replayed)) {
                g_counts[a].Add(*w, -1);
                ++g_counts[a].withdrawn;
                d.withdrawn = w->reason == evade::Reason::Evaded;
                if (set.logEvade)
                    Log("EVADE_WITHDRAWN (a rollback plays %u frame(s) again): %s", g.replayed,
                        evade::Describe(*w, kSide[a], kSide[1 - a]).c_str());
            }
        judge.SetRules(rules);
        if (std::optional<evade::Verdict> v = judge.Feed(f[a], f[1 - a])) {
            g_counts[a].Add(*v, 1);
            if (set.logEvade) Log("%s", evade::Describe(*v, kSide[a], kSide[1 - a]).c_str());
            if (v->reason == evade::Reason::Evaded) d.evaded = std::move(v);
        }
    }
    g.replayed = 0;
    ++g_frames;
}

}  // namespace

Defenders OnFrame(const state::Latest& latest, const track::Tracker& tracker) {
    Defenders out;
    g.replayed = std::max({g.replayed, tracker.Replayed(0), tracker.Replayed(1)});
    const std::optional<state::Fighter>& one = latest[0];
    const std::optional<state::Fighter>& two = latest[1];
    if (latest.Paired() && one && two) JudgeFrame(*one, *two, out);  // else the frame's other side is still to come
    for (int a = 0; a < 2; ++a) out[1 - a].pending = g.judges[a].Pending();
    return out;
}

std::array<std::string, 2> MatchLeft() {
    const unsigned long long frames = g_frames.exchange(0);
    std::array<std::string, 2> out;
    for (int a = 0; a < 2; ++a) {
        Counts& c = g_counts[a];
        int judged = 0;
        std::string by;
        for (int r = 0; r < kReasons; ++r) {
            const int n = c.reasons[r].exchange(0);
            judged += n;
            by += ' ';
            by += evade::Name(static_cast<evade::Reason>(r));
            by += '=';
            by += std::to_string(n);
        }
        char b[128];
        snprintf(b, sizeof b, "%s vs %s judged=%d", kSide[a], kSide[1 - a], judged);
        out[a] = b;
        out[a] += by;
        snprintf(b, sizeof b, " just=%d withdrawn=%d frames=%llu", c.just.exchange(0), c.withdrawn.exchange(0), frames);
        out[a] += b;
    }
    return out;
}

}  // namespace zanzo::verdicts
