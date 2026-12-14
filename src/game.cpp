#include "game.h"

#include <cstdio>

namespace zanzo::game {

namespace {

struct KnownBuild {
    uint32_t stamp, imageSize;
    const char* name;
    uint32_t rootRva;  // where the pattern below finds the root storage in that build (cross-check)
};
// One line per build (tools/check_names.py reads them here too).
constexpr KnownBuild kBuilds[] = {
    {0x6af749a0, 0xa79b000, "26651490 (v3.03.02, 2026-11-20)", 0x9be1ba8},
};

const KnownBuild* Known(const Module& exe) {
    for (const KnownBuild& b : kBuilds)
        if (b.stamp == exe.stamp && b.imageSize == exe.size) return &b;
    return nullptr;
}

}  // namespace

const char* BuildName(const Module& exe) {
    const KnownBuild* b = Known(exe);
    return b ? b->name : "";
}

uintptr_t FindRootStorage(const Module& exe, std::string& how) {
    const Section* text = exe.Find(".text");
    if (!text) {
        how = "no .text section";
        return 0;
    }
    // The battle root's constructor stores itself: mov [rip+storage], r14; mov [r14+28h], bl; mov [r14+88h], bx
    auto hits = Scan(text->start, text->size, "4C 89 35 ?? ?? ?? ?? 41 88 5E 28 66 41 89 9E 88 00 00 00", 4);
    char buf[160];
    if (hits.size() != 1) {
        snprintf(buf, sizeof buf, "pattern found %zu times (1 expected)", hits.size());
        how = buf;
        return 0;
    }
    uintptr_t storage = RipTarget(hits[0], 3, 7);
    const KnownBuild* b = Known(exe);
    const char* known = !b                               ? ""
                        : exe.Rva(storage) == b->rootRva ? ", as expected for this build"
                                                         : ", NOT where it was in this build";
    snprintf(buf, sizeof buf, "storage rva %#llx (code at rva %#llx%s)",
             static_cast<unsigned long long>(exe.Rva(storage)), static_cast<unsigned long long>(exe.Rva(hits[0])),
             known);
    how = buf;
    return storage;
}

bool Players(uintptr_t rootStorage, const Offsets& o, uintptr_t out[2]) {
    uintptr_t storage = RdOr<uintptr_t>(rootStorage, 0);
    for (uintptr_t root : {storage, RdOr<uintptr_t>(storage, 0)}) {
        if (!Plausible(root)) continue;
        bool ok = true;
        for (int side = 0; side < 2 && ok; ++side) {
            uint32_t move;
            out[side] = RdOr<uintptr_t>(root + o.playerSlots + static_cast<uintptr_t>(side) * 8, 0);
            ok = Plausible(out[side]) && Rd(out[side] + o.move, move) && move < 0x10000;
        }
        if (ok) return true;
    }
    return false;
}

MatchClock::Event MatchClock::See(bool players, uint32_t frame) {
    if (!players) {
        bool was = present_;
        present_ = running_ = false;
        return was ? Event::Left : Event::None;
    }
    if (!present_) {  // a counter seen once cannot be said to move
        present_ = true;
        running_ = false;
        last_ = frame;
        return Event::Found;
    }
    const uint32_t before = last_;
    last_ = frame;
    if (frame == 0) {
        running_ = false;
        return Event::None;
    }
    if (running_ || frame == before) return Event::None;
    running_ = true;
    return Event::Started;
}

}  // namespace zanzo::game
