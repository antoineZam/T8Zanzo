#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zanzo {

struct Section {
    std::string name;
    uintptr_t start = 0;
    size_t size = 0;
};

// A module mapped in this process (the game exe), read from its PE headers in memory.
struct Module {
    uintptr_t base = 0;
    size_t size = 0;         // SizeOfImage
    uint32_t stamp = 0;      // compile stamp (TimeDateStamp)
    std::vector<Section> sections;

    const Section* Find(const char* name) const;
    bool InSection(uintptr_t a, const char* name) const;
    bool Contains(uintptr_t a) const { return a >= base && a < base + size; }
    uintptr_t Rva(uintptr_t a) const { return a - base; }
};

bool LoadModule(void* hmodule, Module& out);

// Memory reads that never crash: false if any byte cannot be read.
bool SafeCopy(void* dst, uintptr_t src, size_t n);
template <class T>
bool Rd(uintptr_t a, T& v) {
    return SafeCopy(&v, a, sizeof(T));
}
template <class T>
T RdOr(uintptr_t a, T fallback) {
    T v;
    return Rd(a, v) ? v : fallback;
}
// A user-mode address that could be a pointer (not null, not the first 64 KiB, below the 47-bit limit).
inline bool Plausible(uintptr_t a) { return a >= 0x10000 && a < 0x7FFFFFFFFFFFull; }

// Every start of a pattern ("48 8B 05 ?? ?? ?? ??") in [start, start + size), readable pages only.
std::vector<uintptr_t> Scan(uintptr_t start, size_t size, const char* pattern, size_t maxHits = 256);
// Target of a rip-relative operand: the instruction at `instr`, its disp32 at +dispOffset, its length.
uintptr_t RipTarget(uintptr_t instr, int dispOffset, int length);

// The qwords of [start, start + size) as (offset from start, value), read 0x200 bytes at a time: an unreadable
// piece is skipped.
std::vector<std::pair<size_t, uintptr_t>> Qwords(uintptr_t start, size_t size);

}  // namespace zanzo
