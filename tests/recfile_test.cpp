// Checks the recording's file (src/recfile.*), read back as tools/find_fields.py reads it: the header, a side's first
// frame from 0s, then only the words that changed, runs a few unchanged words apart joined, a frame without a change,
// a player struct that moved and a restart written whole again, the poses (NaN kept), and a hundred frames of random
// changes read back word for word. No Windows: runs on Linux too.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "../src/recfile.h"
#include "testing.h"

using namespace zanzo;
using recfile::kWords;
using testing::Check;

namespace {

// Reads a recording as the analysis does: each side's words rebuilt frame after frame.
struct Reader {
    explicit Reader(const std::vector<uint8_t>& data) : in(data) {}
    const std::vector<uint8_t>& in;
    size_t at = 0;
    bool ok = true;
    std::vector<uint32_t> words[2] = {std::vector<uint32_t>(kWords), std::vector<uint32_t>(kWords)};
    struct Frame {
        uint32_t number = 0, ms = 0;
        recfile::Side sides[2];
        uint32_t flags[2] = {}, runs[2] = {};
    };

    template <class T>
    T Get() {
        T v{};
        if (at + sizeof v > in.size()) {
            ok = false;
            return v;
        }
        memcpy(&v, in.data() + at, sizeof v);
        at += sizeof v;
        return v;
    }

    bool Header(recfile::Header& h) {
        if (in.size() < recfile::kHeaderSize || memcmp(in.data(), recfile::kMagic, sizeof recfile::kMagic) != 0)
            return false;
        at = sizeof recfile::kMagic;
        const uint32_t version = Get<uint32_t>(), span = Get<uint32_t>();
        h.exeStamp = Get<uint32_t>();
        h.exeSize = Get<uint32_t>();
        h.move = Get<uint32_t>();
        h.moveFrame = Get<uint32_t>();
        h.frame = Get<uint32_t>();
        h.input = Get<uint32_t>();
        at = recfile::kHeaderSize;
        return ok && version == recfile::kVersion && span == recfile::kSpan;
    }

    bool Next(Frame& f) {
        if (at >= in.size() || Get<uint32_t>() != recfile::kFrameTag) return false;
        f.number = Get<uint32_t>();
        f.ms = Get<uint32_t>();
        for (int s = 0; s < 2; ++s) {
            recfile::Side& side = f.sides[s];
            side.player = Get<uint64_t>();
            side.readable = Get<uint32_t>();
            f.flags[s] = Get<uint32_t>();
            for (double& v : side.root.v) v = Get<double>();
            for (double& v : side.body.v) v = Get<double>();
            if (f.flags[s] & recfile::kWhole) words[s].assign(kWords, 0);
            f.runs[s] = Get<uint32_t>();
            for (uint32_t r = 0; r < f.runs[s] && ok; ++r) {
                const uint32_t first = Get<uint16_t>(), n = Get<uint16_t>();
                if (first + n > kWords) return ok = false;
                for (uint32_t i = 0; i < n; ++i) words[s][first + i] = Get<uint32_t>();
            }
        }
        return ok;
    }
};

bool Same(const uint32_t* a, const std::vector<uint32_t>& b) { return memcmp(a, b.data(), size_t{kWords} * 4) == 0; }

// The same "random" numbers at every run (xorshift): a failure can be played again.
uint32_t Random(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

}  // namespace

int Run() {
    std::vector<uint8_t> out;
    recfile::Header written;
    written.exeStamp = 0x6af749a0;
    written.exeSize = 0xa79b000;
    written.move = 0x550;
    written.moveFrame = 0x3B4;
    written.frame = 0x15C8;
    written.input = 0x2964;
    recfile::WriteHeader(written, out);
    Check(out.size() == recfile::kHeaderSize && memcmp(out.data(), "ZANZOREC", 8) == 0, "the header: 64 bytes, magic");

    recfile::Encoder enc;
    recfile::Side sides[2];
    sides[0].player = 0x1000;
    sides[0].readable = recfile::kSpan;
    sides[1].player = 0x2000;
    sides[1].readable = 0x8000;
    sides[0].root.v[1] = 120.5;  // y of P1's root; the rest of the poses unknown
    uint32_t* p1 = enc.Words(0);
    uint32_t* p2 = enc.Words(1);
    p1[0x550 / 4] = 1452;
    p1[0x3B4 / 4] = 1;
    p2[10] = 7;
    enc.Frame(0, 0, sides, out);  // 1: whole, from 0s
    p1[0x3B4 / 4] = 2;            // 2: one word
    p2[100] = 1, p2[103] = 1;     // two words apart by 2 unchanged: one run
    p2[200] = 1, p2[204] = 1;     // apart by 3: two runs
    enc.Frame(1, 16, sides, out);
    enc.Frame(2, 33, sides, out);  // 3: no change
    sides[1].player = 0x3000;      // 4: P2's struct moved: whole again
    enc.Frame(3, 50, sides, out);
    enc.Restart();  // 5: both whole
    enc.Frame(4, 66, sides, out);

    Reader rd{out};
    recfile::Header h;
    Check(rd.Header(h) && h.exeStamp == 0x6af749a0 && h.move == 0x550 && h.moveFrame == 0x3B4 && h.frame == 0x15C8 &&
              h.input == 0x2964,
          "the header reads back: version, span, stamp, our offsets");
    Reader::Frame f;
    Check(rd.Next(f) && f.number == 0 && f.flags[0] == recfile::kWhole && f.flags[1] == recfile::kWhole &&
              f.runs[0] == 2 && f.runs[1] == 1 && rd.words[0][0x550 / 4] == 1452 && rd.words[0][0x3B4 / 4] == 1 &&
              rd.words[1][10] == 7,
          "frame 1: both sides whole, only the words that are not 0");
    Check(f.sides[0].player == 0x1000 && f.sides[1].readable == 0x8000 && f.sides[0].root.v[1] == 120.5 &&
              std::isnan(f.sides[0].root.v[0]) && std::isnan(f.sides[1].body.v[5]),
          "the address, the readable bytes and the poses read back, NaN kept");
    Check(rd.Next(f) && f.number == 1 && f.ms == 16 && f.flags[0] == 0 && f.runs[0] == 1 && f.runs[1] == 3 &&
              Same(p1, rd.words[0]) && Same(p2, rd.words[1]),
          "frame 2: what changed only; 2 unchanged words join a run, 3 split it");
    Check(rd.Next(f) && f.runs[0] == 0 && f.runs[1] == 0, "frame 3: nothing changed, no run");
    Check(rd.Next(f) && f.flags[0] == 0 && f.flags[1] == recfile::kWhole && Same(p2, rd.words[1]),
          "frame 4: P2's struct moved, written whole");
    Check(rd.Next(f) && f.flags[0] == recfile::kWhole && f.flags[1] == recfile::kWhole && Same(p1, rd.words[0]),
          "frame 5: after a restart, both whole");
    Check(!rd.Next(f) && rd.at == out.size(), "the end of the file");
    // A frame: 12 bytes, 116 a side, then its runs: 4 bytes a run and 4 a word. Runs of P1 | P2: frame 1: 8 + 8 | 8;
    // frame 2: 8 | 20 (100 to 103) + 8 + 8; frame 3: none; frame 4: none | 8 + 20 + 8 + 8; frame 5: 16 | 44.
    constexpr size_t kFrame = 12 + 2 * 116, kRuns = 24 + 44 + 0 + 44 + 60;
    Check(out.size() == recfile::kHeaderSize + 5 * kFrame + kRuns,
          "the file holds nothing more: " + std::to_string(out.size()) + " bytes");

    // A hundred frames of random changes, some words in runs, read back word for word.
    std::vector<uint8_t> fuzz;
    recfile::Encoder e2;
    Reader r2{fuzz};
    uint32_t seed = 12345;
    bool same = true;
    for (uint32_t n = 0; n < 100; ++n) {
        for (int s = 0; s < 2; ++s) {
            const int changes = static_cast<int>(Random(seed) % 400);
            for (int c = 0; c < changes; ++c) {
                const uint32_t w = Random(seed) % kWords, len = 1 + Random(seed) % 6;
                for (uint32_t i = w; i < w + len && i < kWords; ++i) e2.Words(s)[i] = Random(seed);
            }
        }
        if (n == 50) e2.Restart();
        e2.Frame(n, n * 16, sides, fuzz);
        Reader::Frame g;
        same = same && r2.Next(g) && g.number == n && Same(e2.Words(0), r2.words[0]) && Same(e2.Words(1), r2.words[1]);
    }
    Check(same && r2.at == fuzz.size(), "100 frames of random changes read back word for word");
    return testing::Verdict();
}

#ifdef _WIN32
int wmain() { return Run(); }
#else
int main() { return Run(); }
#endif
