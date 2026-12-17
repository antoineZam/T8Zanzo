#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace zanzo {

struct Section {
    std::string name;
    uintptr_t start = 0;
    size_t size = 0;
};

// A module mapped in this process (the game exe), read from its PE headers in memory (a PE32+ image).
struct Module {
    uintptr_t base = 0;
    size_t size = 0;     // SizeOfImage
    uint32_t stamp = 0;  // compile stamp (TimeDateStamp)
    std::vector<Section> sections;

    const Section* Find(const char* name) const;
    bool InSection(uintptr_t a, const char* name) const;
    bool Contains(uintptr_t a) const { return a >= base && a < base + size; }
    uintptr_t Rva(uintptr_t a) const { return a - base; }
};

bool LoadModule(void* hmodule, Module& out);
// The full path of a loaded module (nullptr: the exe), whatever its length; "" if unknown.
std::wstring ModulePath(void* hmodule);
// The file name of a loaded module ("Zanzo.asi"), as log text; "?" if unknown.
std::string ModuleName(void* hmodule);
// A loaded module's file version from its version resource ("9.7.0.0"), "?" if it has none. Read in memory, so
// without VERSION.dll (not a known DLL: loading it by name could pick up a planted copy).
std::string ModuleVersion(void* hmodule);
// Text for the log: ASCII kept, any other character shown as '?'.
std::string Ascii(std::wstring_view text);

// "Some.asi+0x1a2b0": the loaded module an address is in and its offset there ("?+0x..." if none).
std::string CodeWhere(uintptr_t a);

// A fault that a guarded call (__try / __except) stopped: its exception code (0: none) and where it happened.
struct Fault {
    uint32_t code = 0;
    uintptr_t at = 0;
};
// The filter of such an __except: keeps the fault (`info` is GetExceptionInformation()'s) and handles it.
int CatchFault(const void* info, Fault& out);
// After the __except block (not inside it): what a stack overflow took is given back (_resetstkoflw: the thread's guard
// page), so that a later overflow is caught too instead of ending the process.
void AfterFault(const Fault& f);
// "exception 0xc0000005 at Polaris-Win64-Shipping.exe+0x1a2b0".
std::string Describe(const Fault& f);

// Memory reads that never crash: false if any byte cannot be read.
bool SafeCopy(void* dst, uintptr_t src, size_t n);
// How many of the n bytes from `start` can be read in one go: committed pages, readable, without a guard (asked of the
// system, nothing is read: a guard page touched would lose its guard). 0 if the first byte cannot be read.
size_t ReadableBytes(uintptr_t start, size_t n);
template <class T>
bool Rd(uintptr_t a, T& v) {
    static_assert(std::is_trivially_copyable_v<T>, "a value read from the game's memory is a plain copy of its bytes");
    return SafeCopy(&v, a, sizeof(T));
}
template <class T>
T RdOr(uintptr_t a, T fallback) {
    T v;
    return Rd(a, v) ? v : fallback;
}
// The address of a vtable's entry number `slot`.
inline uintptr_t VtableEntry(uintptr_t vtable, int slot) {
    return vtable + static_cast<uintptr_t>(slot) * sizeof(uintptr_t);
}
// A user-mode address that could be a pointer (not null, not the first 64 KiB, below the 47-bit limit).
inline bool Plausible(uintptr_t a) { return a >= 0x10000 && a < 0x7FFFFFFFFFFFull; }

// Every start of a pattern ("48 8B 05 ?? ?? ?? ??") in [start, start + size), readable pages only; none if the
// pattern text is not hex bytes and wildcards.
std::vector<uintptr_t> Scan(uintptr_t start, size_t size, const char* pattern, size_t maxHits = 256);
// Target of a rip-relative operand: the instruction at `instr`, its disp32 at +dispOffset, its length.
uintptr_t RipTarget(uintptr_t instr, int dispOffset, int length);

}  // namespace zanzo
