#include "recfile.h"

#include <bit>
#include <cstring>
#include <limits>
#include <type_traits>

namespace zanzo::recfile {

static_assert(std::endian::native == std::endian::little, "the file is written as the memory holds it");
static_assert(kWords <= 0xFFFF, "a run's first word and length fit in 16 bits");

namespace {

void Put(std::vector<uint8_t>& out, const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    out.insert(out.end(), b, b + n);
}

template <class T>
void Put(std::vector<uint8_t>& out, T v) {
    static_assert(std::is_trivially_copyable_v<T>);
    Put(out, &v, sizeof v);
}

}  // namespace

void WriteHeader(const Header& h, std::vector<uint8_t>& out) {
    const size_t at = out.size();
    Put(out, kMagic, sizeof kMagic);
    for (uint32_t v : {kVersion, kSpan, h.exeStamp, h.exeSize, h.move, h.moveFrame, h.frame, h.input}) Put(out, v);
    out.resize(at + kHeaderSize, 0);
}

Pose Pose::Unknown() {
    Pose p{};
    for (double& v : p.v) v = std::numeric_limits<double>::quiet_NaN();
    return p;
}

Encoder::Encoder() {
    for (int s = 0; s < 2; ++s) {
        cur_[s].assign(kWords, 0);
        prev_[s].assign(kWords, 0);
    }
}

void Encoder::Frame(uint32_t number, uint32_t ms, const Side sides[2], std::vector<uint8_t>& out) {
    Put(out, kFrameTag);
    Put(out, number);
    Put(out, ms);
    for (int s = 0; s < 2; ++s) {
        const Side& side = sides[s];
        if (side.player != player_[s]) whole_[s] = true;  // another struct: its words are not those of the one before
        const bool whole = whole_[s];
        Put(out, side.player);
        Put(out, side.readable);
        Put(out, whole ? kWhole : 0U);
        Put(out, side.root.v, sizeof side.root.v);
        Put(out, side.body.v, sizeof side.body.v);
        const uint32_t* cur = cur_[s].data();
        const uint32_t* before = prev_[s].data();
        auto differs = [&](uint32_t i) { return cur[i] != (whole ? 0U : before[i]); };
        const size_t countAt = out.size();
        Put(out, 0U);  // the number of runs, written once known
        uint32_t runs = 0;
        for (uint32_t i = 0; i < kWords;) {
            if (!differs(i)) {
                ++i;
                continue;
            }
            uint32_t last = i;  // the run's last word that differs
            for (uint32_t j = i + 1; j < kWords && j <= last + kJoin + 1; ++j)
                if (differs(j)) last = j;
            Put(out, static_cast<uint16_t>(i));
            Put(out, static_cast<uint16_t>(last - i + 1));
            Put(out, cur + i, size_t{last - i + 1} * sizeof *cur);
            ++runs;
            i = last + 1;
        }
        memcpy(out.data() + countAt, &runs, sizeof runs);
        memcpy(prev_[s].data(), cur, size_t{kWords} * sizeof *cur);
        player_[s] = side.player;
        whole_[s] = false;
    }
}

}  // namespace zanzo::recfile
