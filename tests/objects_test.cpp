// Checks ue::IsLiveObject on a GUObjectArray made here (its chunk table, the count of its objects, FUObjectItems of 24
// bytes): an object whose InternalIndex leads back to it is live; one whose slot holds another object, or whose index
// is negative or past the array's count, is not, also when the slot past the count, or a chunk past the table, would
// hold it (the index is bounded before anything is read there).
#include <cstdint>
#include <cstring>
#include <vector>

#include "../src/ue.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

struct FakeObject {
    uint8_t mem[0x40] = {};
    explicit FakeObject(int32_t index) { memcpy(mem + ue::kObjIndex, &index, sizeof index); }
    uintptr_t Address() const { return reinterpret_cast<uintptr_t>(mem); }
};

constexpr int kItem = 0x18;  // FUObjectItem: Object, Flags, ClusterRootIndex, SerialNumber

void Put(std::vector<uint8_t>& chunk, int slot, const FakeObject& o) {
    const uintptr_t a = o.Address();
    memcpy(chunk.data() + static_cast<size_t>(slot) * kItem, &a, sizeof a);
}

}  // namespace

int wmain() {
    FakeObject a(2), b(3), negative(-1), past(5), far(0x10000);
    std::vector<uint8_t> chunk0(size_t{8} * kItem), chunk1(size_t{8} * kItem);
    Put(chunk0, 2, a);
    Put(chunk0, 3, a);     // b's slot holds another object
    Put(chunk0, 5, past);  // past the count (4), yet its slot holds it
    Put(chunk1, 0, far);   // chunk 1 is past the table the count needs, yet it holds it
    const uintptr_t chunks[2] = {reinterpret_cast<uintptr_t>(chunk0.data()),
                                 reinterpret_cast<uintptr_t>(chunk1.data())};
    uint8_t array[0x30] = {};  // FUObjectArray: the chunk table at +0x10, the count at +0x24
    const uintptr_t table = reinterpret_cast<uintptr_t>(chunks);
    const int32_t count = 4;
    memcpy(array + 0x10, &table, sizeof table);
    memcpy(array + 0x24, &count, sizeof count);
    ue::E.objects = reinterpret_cast<uintptr_t>(array);
    ue::E.itemSize = kItem;

    Check(ue::NumObjects() == 4 && ue::ObjectAt(2) == a.Address(), "the array made: 4 objects, object 2 at its slot");
    Check(ue::IsLiveObject(a.Address()), "an object whose index leads back to it: live");
    Check(!ue::IsLiveObject(b.Address()), "one whose slot holds another object: not live");
    Check(!ue::IsLiveObject(negative.Address()), "a negative index: not live");
    Check(!ue::IsLiveObject(past.Address()), "an index past the count: not live, though the slot there holds it");
    Check(!ue::IsLiveObject(far.Address()), "an index in a chunk past the table: not live, the table not read there");
    Check(!ue::IsLiveObject(0) && !ue::IsLiveObject(0x1234), "no object, an address no object can have: not live");
    ue::E.objects = 0;
    Check(!ue::IsLiveObject(a.Address()), "no array found yet: nothing is live");
    return testing::Verdict();
}
