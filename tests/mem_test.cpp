// Checks the memory and module helpers: the pattern scan (wildcards, a cap on hits; a malformed pattern finds
// nothing and returns), rip-relative targets, safe reads, how far memory can be read, this exe's PE headers, module
// names, paths and versions.
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/mem.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

// Two "mov rax, [rip+disp32]", in .rdata.
alignas(16) const uint8_t kCode[] = {0x90, 0x48, 0x8B, 0x05, 0x10, 0x00, 0x00, 0x00,
                                     0x90, 0x48, 0x8B, 0x05, 0x20, 0x00, 0x00, 0x00};

}  // namespace

int wmain() {
    const auto start = reinterpret_cast<uintptr_t>(kCode);
    std::vector<uintptr_t> hits = Scan(start, sizeof kCode, "48 8B 05 ?? 00 00 00");
    Check(hits.size() == 2 && hits[0] == start + 1 && hits[1] == start + 9, "two hits with a wildcard");
    Check(Scan(start, sizeof kCode, "48 8B 05", 1).size() == 1, "maxHits caps the hits");
    Check(Scan(start, sizeof kCode, "48 XY 05").empty(), "a malformed pattern finds nothing, and returns");
    Check(Scan(start, sizeof kCode, "48 100").empty(), "a value above a byte is refused");
    Check(Scan(start, sizeof kCode, "").empty(), "an empty pattern finds nothing");
    Check(RipTarget(start + 1, 3, 7) == start + 1 + 7 + 0x10, "rip-relative target");

    uint64_t v = 0;
    Check(!Rd(0x10, v), "an address in the first 64 KiB is refused");
    Check(!Rd(0x7FFF00000000ull, v), "an unmapped address is refused");
    Check(Rd(start + 1, v) && (v & 0xFFFFFF) == 0x058B48, "a mapped address is read");

    // Two pages, the second one not readable: what ReadableBytes says of each part.
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const size_t page = si.dwPageSize;
    auto* two = static_cast<uint8_t*>(VirtualAlloc(nullptr, 2 * page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    DWORD old = 0;
    const bool made = two && VirtualProtect(two + page, page, PAGE_NOACCESS, &old);
    const auto at = reinterpret_cast<uintptr_t>(two);
    Check(made && ReadableBytes(at, 2 * page) == page && ReadableBytes(at + 16, 64) == 64 &&
              ReadableBytes(at + page - 8, 64) == 8 && ReadableBytes(at + page, 64) == 0,
          "readable bytes: up to the page that cannot be read, none from it");
    Check(ReadableBytes(0x10, 64) == 0, "readable bytes: none in the first 64 KiB");
    if (two) VirtualFree(two, 0, MEM_RELEASE);

    Module exe;
    Check(LoadModule(GetModuleHandleW(nullptr), exe) && exe.Find(".text") && exe.InSection(start, ".rdata"),
          "this exe's PE headers: .text found, the test bytes in .rdata");
    Check(!LoadModule(const_cast<uint8_t*>(kCode), exe), "bytes without the MZ and PE signatures are not a module");

    std::string name = ModuleName(nullptr);
    Check(name == "mem_test.exe", "module name: " + name);
    Check(ModulePath(nullptr).size() > name.size(), "module path: the folder and the name");
    Check(Ascii(L"abé") == "ab?", "log text: a non-ASCII character shown as ?");
    std::string version = ModuleVersion(GetModuleHandleW(L"kernel32.dll"));
    Check(version != "?" && std::count(version.begin(), version.end(), '.') == 3, "kernel32's version: " + version);
    Check(ModuleVersion(GetModuleHandleW(nullptr)) == "?", "no version resource: ?");
    return testing::Verdict();
}
