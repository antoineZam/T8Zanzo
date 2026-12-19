#include "verdicts.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <optional>

#include "evade.h"
#include "format.h"
#include "log.h"
#include "perf.h"
#include "settings.h"

namespace zanzo::verdicts {

namespace {

using evade::kReasons;
constexpr const char* kSide[2] = {"P1", "P2"};

// One direction's anticipated verdicts in the match, counted when the verdict on their attack carries them (a
// withdrawn verdict takes its own away) or when their attack ended before its first active frame.
struct Anticipations {
    std::atomic<int> reasons[kReasons] = {}, just{0}, earliest{0};
    // The EVADEs (the afterimage they show): confirmed by the verdict's EVADE, or taken away (the attack touched D, the
    // verdict refused it, the attack ended before its first active frame); and the verdict's EVADEs that were not
    // anticipated ones (shown at the verdict), by the anticipated verdict's reason ([kReasons]: none was given).
    std::atomic<int> confirmed{0}, hit{0}, blocked{0}, refused{0}, unanswered{0}, missed[kReasons + 1] = {};
    std::atomic<uint64_t> sooner{0}, soonest{0}, given{0};  // frames from them to the verdict's EVADE, over `given`
    void Add(const evade::Anticipation& a, int n) {
        reasons[static_cast<int>(a.reason)] += n;
        if (a.just) just += n;
        if (a.earliest) earliest += n;
    }
    void Add(const evade::Verdict& v, int n) {
        const bool rule = v.reason == evade::Reason::Evaded;
        if (!v.anticipated) {  // none was given (evade_ahead = 0)
            if (rule) missed[kReasons] += n;
            return;
        }
        const evade::Anticipation& a = *v.anticipated;
        Add(a, n);
        if (a.reason != evade::Reason::Evaded) {
            if (rule) missed[static_cast<int>(a.reason)] += n;
            return;
        }
        (rule                                   ? confirmed
         : v.contact == evade::Contact::Hit     ? hit
         : v.contact == evade::Contact::Blocked ? blocked
                                                : refused) += n;
    }
    void Given(const evade::Verdict& v) {  // how much sooner, for the verdicts given (not taken away)
        if (!v.anticipated || v.anticipated->reason != evade::Reason::Evaded || v.reason != evade::Reason::Evaded)
            return;
        const uint64_t frames = v.anticipated->ahead + v.waited;
        ++given;
        sooner += frames;
        if (frames > soonest) soonest = frames;
    }
    void Unanswered(const evade::Anticipation& a) {
        Add(a, 1);
        if (a.reason == evade::Reason::Evaded) ++unanswered;
    }
    // "given=12 evaded=4 ... | of the 4 EVADEs: ...", and from 0 again.
    std::string Take() {
        int all = 0;
        std::string out;
        for (int r = 0; r < kReasons; ++r) {
            const auto reason = static_cast<evade::Reason>(r);
            const int n = reasons[r].exchange(0);
            all += n;
            if (!evade::OfAnticipation(reason)) continue;  // no contact known yet
            out += ' ';
            out += evade::Name(reason);
            out += '=';
            out += std::to_string(n);
        }
        char b[320];
        const int c = confirmed.exchange(0), h = hit.exchange(0), k = blocked.exchange(0), x = refused.exchange(0);
        const int u = unanswered.exchange(0);
        const uint64_t n = given.exchange(0), s = sooner.exchange(0), most = soonest.exchange(0);
        snprintf(b, sizeof b,
                 " just=%d earliest=%d | of the %d EVADEs: %d confirmed by the verdict, %.1f frame(s) sooner (%llu at "
                 "most); %d hit, %d blocked, %d refused by the verdict, %d ended before their first active frame | "
                 "the verdict's EVADEs not anticipated (shown at the verdict):",
                 just.exchange(0), earliest.exchange(0), c + h + k + x + u, c,
                 n ? static_cast<double>(s) / static_cast<double>(n) : 0.0, Ull(most), h, k, x, u);
        std::string line = "given=" + std::to_string(all);
        line += out;
        line += b;
        int late = 0;
        std::string why;
        for (int r = 0; r <= kReasons; ++r) {
            const int m = missed[r].exchange(0);
            late += m;
            if (r == kReasons || (r != 0 && evade::OfAnticipation(static_cast<evade::Reason>(r))))
                why += std::string(" ") + (r == kReasons ? "none given" : evade::Name(static_cast<evade::Reason>(r))) +
                       "=" + std::to_string(m);
        }
        line += ' ' + std::to_string(late) + " (" + why.substr(1) + ")";
        return line;
    }
};

// One direction's verdicts in the match: written on the game thread, read and cleared on the watch thread when the
// match is left.
struct Counts {
    std::atomic<int> reasons[kReasons] = {}, just{0}, withdrawn{0};
    Anticipations ahead;
    // How soon the verdicts given came (an EVADE is when the afterimage is shown): for the EVADEs, the frames from the
    // first active frame (Verdict::waited), the longest, and the window's part (its frames after the first); for
    // every verdict, the time the pair waited for the defender's reading when it came at an earlier pass.
    std::atomic<uint64_t> evades{0}, waited{0}, inWindow{0}, longest{0}, given{0};
    perf::Stat pairWait;
    void Add(const evade::Verdict& v, int n) {
        reasons[static_cast<int>(v.reason)] += n;
        if (v.just) just += n;
        ahead.Add(v, n);
    }
    void Given(const evade::Verdict& v, uint64_t wait) {
        ++given;
        ahead.Given(v);
        if (wait) pairWait.Add(wait);
        if (v.reason != evade::Reason::Evaded) return;
        ++evades;
        waited += v.waited;
        inWindow += v.activeEnd - v.activeStart;
        if (v.waited > longest) longest = v.waited;
    }
    // " | EVADEs 1.0 frame(s) after the first active frame (0.0 in the window), 1 at most | the defender read at an
    // earlier pass for 3 of 148 verdicts: waited 3 x 5.1 us (max 9.0)", and from 0 again.
    std::string Delays(uint64_t ticksPerSecond) {
        char b[160];
        const uint64_t n = evades.exchange(0), w = waited.exchange(0), in = inWindow.exchange(0);
        const uint64_t most = longest.exchange(0);
        if (n)
            snprintf(b, sizeof b,
                     " | EVADEs %.1f frame(s) after the first active frame (%.1f in the window), %llu at most",
                     static_cast<double>(w) / static_cast<double>(n), static_cast<double>(in) / static_cast<double>(n),
                     Ull(most));
        else
            snprintf(b, sizeof b, " | no EVADE");
        std::string out = b;
        const perf::Stat::Taken pairs = pairWait.Take();
        snprintf(b, sizeof b, " | the defender read at an earlier pass for %llu of %llu verdicts", Ull(pairs.count),
                 Ull(given.exchange(0)));
        out += b;
        if (pairs.count) out += ": " + perf::Describe("waited", pairs, ticksPerSecond);
        return out;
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

// Both judges fed a game frame: P1 and P2 as they were at it, read `read[s]` before the pass that pairs them (0: at
// it). What they decided goes into `out`.
void JudgeFrame(const state::Fighter& one, const state::Fighter& two, const uint64_t read[2], Defenders& out) {
    if (one.player != g.players[0] || two.player != g.players[1]) {  // other fighters: nothing of those before
        g = Judging();
        g.players[0] = one.player;
        g.players[1] = two.player;
    }
    const settings::Settings& set = settings::Current();
    const evade::Rules rules = settings::EvadeRules(set);
    const evade::Fighter f[2] = {state::ForRule(one), state::ForRule(two)};
    const bool log = set.logEvade && LogIsOn();  // nothing described for no log
    for (int a = 0; a < 2; ++a) {
        evade::Judge& judge = g.judges[a];
        Defender& d = out[1 - a];
        if (g.replayed) {
            const std::optional<evade::Verdict> w = judge.Rewind(g.replayed);
            for (const evade::Cue& c : judge.Cued()) d.cues.Add(c);  // what it showed in the frames undone
            if (w) {
                g_counts[a].Add(*w, -1);
                ++g_counts[a].withdrawn;
                d.withdrawn = w->reason == evade::Reason::Evaded;
                if (log)
                    Log("EVADE_WITHDRAWN (a rollback plays %u frame(s) again): %s", g.replayed,
                        evade::Describe(*w, kSide[a], kSide[1 - a]).c_str());
            }
        }
        judge.SetRules(rules);
        if (const std::optional<evade::Verdict> v = judge.Feed(f[a], f[1 - a])) {
            g_counts[a].Add(*v, 1);
            g_counts[a].Given(*v, read[1 - a]);
            if (log) {
                Log("%s", evade::Describe(*v, kSide[a], kSide[1 - a]).c_str());
                if (v->anticipated) Log("%s", evade::Outcome(*v->anticipated, &*v, kSide[a], kSide[1 - a]).c_str());
            }
            if (v->reason == evade::Reason::Evaded) d.evaded = v;
        }
        if (const std::optional<evade::Anticipation>& u = judge.Unanswered()) {  // its move ended before its window
            g_counts[a].ahead.Unanswered(*u);
            if (log) Log("%s", evade::Outcome(*u, nullptr, kSide[a], kSide[1 - a]).c_str());
        }
        if (const std::optional<evade::Anticipation>& x = judge.Anticipated()) {
            d.anticipated = x;
            if (log) Log("%s", evade::Describe(*x, kSide[a], kSide[1 - a]).c_str());
        }
        for (const evade::Cue& c : judge.Cued()) d.cues.Add(c);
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
    const uint64_t read[2] = {latest.Time() - latest.At(0), latest.Time() - latest.At(1)};
    if (latest.Paired() && one && two) JudgeFrame(*one, *two, read, out);  // else the frame's other side is to come
    for (int a = 0; a < 2; ++a) out[1 - a].pending = g.judges[a].Pending();
    return out;
}

std::array<std::string, 4> MatchLeft(uint64_t ticksPerSecond) {
    const unsigned long long frames = g_frames.exchange(0);
    std::array<std::string, 4> out;
    for (int a = 0; a < 2; ++a) {
        Counts& c = g_counts[a];
        int judged = 0;
        std::string by;
        for (int r = 0; r < kReasons; ++r) {
            const int n = c.reasons[r].exchange(0);
            judged += n;
            if (!evade::OfVerdict(static_cast<evade::Reason>(r))) continue;  // the line is the anticipated verdict's
            by += ' ';
            by += evade::Name(static_cast<evade::Reason>(r));
            by += '=';
            by += std::to_string(n);
        }
        char b[128];
        snprintf(b, sizeof b, "EVADE %s vs %s judged=%d", kSide[a], kSide[1 - a], judged);
        out[a] = b;
        out[a] += by;
        snprintf(b, sizeof b, " just=%d withdrawn=%d frames=%llu", c.just.exchange(0), c.withdrawn.exchange(0), frames);
        out[a] += b;
        out[a] += c.Delays(ticksPerSecond);
        snprintf(b, sizeof b, "ANTICIPATE %s vs %s ", kSide[a], kSide[1 - a]);
        out[2 + a] = b;
        out[2 + a] += c.ahead.Take();
    }
    return out;
}

}  // namespace zanzo::verdicts
