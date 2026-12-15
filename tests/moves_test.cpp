// moves_test: TKMovesets' offsets found in a fake player struct at the shift where they are (MOVE_REC, J3 study),
// and read there.
#include <memory>

#include "../src/moves.h"
#include "testing.h"

using zanzo::testing::Check;
namespace moves = zanzo::moves;

namespace {

constexpr size_t kMoveSize = 0x448;
constexpr size_t kBefore = 0x800;  // room before the player for the negative shifts

template <class T>
void Put(uint8_t* at, T v) {
    memcpy(at, &v, sizeof v);
}
uintptr_t Addr(const void* p) { return reinterpret_cast<uintptr_t>(p); }

// A moveset of three move records; the third is the dash-forward punch, active on frames 13 and 14.
struct FakeMoveset {
    uint8_t root[0x300] = {};
    uint8_t records[3 * kMoveSize] = {};
    char name[16] = "Rei_df1";
    FakeMoveset() {
        Put(root + 0x230, Addr(records));
        Put(root + 0x238, uint64_t{3});
        uint8_t* third = records + 2 * kMoveSize;
        Put(third + 0x40, Addr(name));
        Put(third + 0x158, uint32_t{13});
        Put(third + 0x15C, uint32_t{14});
        Put(third + 0x160, uint32_t{13});
        Put(third + 0x164, uint32_t{14});
    }
    uintptr_t Record(size_t n) const { return Addr(records + n * kMoveSize); }
};

// A player struct with TKMovesets' fields written `shift` bytes from where ours starts.
struct FakeStruct {
    uint8_t mem[kBefore + 0x4800] = {};
    uintptr_t Player() const { return Addr(mem + kBefore); }
    void Place(int shift, const FakeMoveset& m, uintptr_t current, uint32_t timer = 13) {
        uint8_t* base = mem + kBefore + shift;
        Put(base + 0x3B50, Addr(m.root));
        Put(base + 0x3E0, current);
        Put(base + 0x390, timer);
    }
};

bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

}  // namespace

int wmain() {
    const auto m = std::make_unique<FakeMoveset>();
    for (int shift : {0, 0x24, 0x90, -0x40, 0x3F8}) {
        const auto f = std::make_unique<FakeStruct>();
        f->Place(shift, *m, m->Record(2));
        const int found = moves::FindShift(f->Player());
        Check(found == shift, "the fields at " + std::to_string(shift) + ": found at " + std::to_string(found));
    }
    {
        const auto f = std::make_unique<FakeStruct>();
        f->Place(0, *m, m->Record(2));
        const std::string line = moves::Describe(f->Player(), 0, 14);
        Check(line == "+0: record #2 of 3 'Rei_df1', active 13-14 (hitbox 0: 13-14), timer 13 (ours 14)",
              "the record read as is | " + line);
    }
    {
        const auto f = std::make_unique<FakeStruct>();
        f->Place(0x90, *m, m->Record(2));
        Check(Has(moves::Describe(f->Player(), 0x90, 14), "+0x90: record #2 of 3 'Rei_df1', active 13-14"),
              "the record read at +0x90 | " + moves::Describe(f->Player(), 0x90, 14));
        Check(Has(moves::Describe(f->Player(), 0, 14), "+0: no moveset (root 0)"),
              "nothing read as is | " + moves::Describe(f->Player(), 0, 14));
    }
    {
        const auto f = std::make_unique<FakeStruct>();
        f->Place(-0x40, *m, m->Record(1));
        Check(Has(moves::Describe(f->Player(), -0x40, 9), "-0x40: record #1 of 3 '', active 0-0"),
              "a shift before our struct, a record without a name | " + moves::Describe(f->Player(), -0x40, 9));
    }
    {
        const auto f = std::make_unique<FakeStruct>();
        Check(moves::FindShift(f->Player()) == moves::kNoShift, "no moveset anywhere: none found");
        f->Place(0, *m, m->Record(1) + 8);
        Check(moves::FindShift(f->Player()) == moves::kNoShift, "the current move between two records: none found");
        Check(Has(moves::Describe(f->Player(), 0, 1), "+0: 3 moves, current 0x"),
              "said so | " + moves::Describe(f->Player(), 0, 1));
        f->Place(0, *m, m->Record(3));
        Check(moves::FindShift(f->Player()) == moves::kNoShift, "the current move past the table: none found");
        f->Place(0, *m, 0);
        Check(moves::FindShift(f->Player()) == moves::kNoShift, "no current move: none found");
    }
    {
        const auto f = std::make_unique<FakeStruct>();
        f->Place(0x400 + 8, *m, m->Record(2));
        Check(moves::FindShift(f->Player()) == moves::kNoShift, "beyond the search: none found");
    }
    {
        const auto f = std::make_unique<FakeStruct>();
        f->Place(0x48, *m, m->Record(2));
        f->Place(-0x10, *m, m->Record(0));
        Check(moves::FindShift(f->Player()) == -0x10, "two layouts: the nearest wins");
        f->Place(0x24, *m, m->Record(1));
        Check(moves::FindShift(f->Player()) == 0x24, "the 0x24 of our move frame before any other but +0");
        f->Place(0, *m, m->Record(1));
        Check(moves::FindShift(f->Player()) == 0, "and +0 first");
    }
    return zanzo::testing::Verdict();
}
