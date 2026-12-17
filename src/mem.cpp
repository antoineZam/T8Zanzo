#include "mem.h"

#include <malloc.h>
#include <windows.h>
#include <winver.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace zanzo {

const Section* Module::Find(const char* name) const {
    for (const Section& s : sections)
        if (s.name == name) return &s;
    return nullptr;
}

bool Module::InSection(uintptr_t a, const char* name) const {
    const Section* s = Find(name);
    return s && a >= s->start && a < s->start + s->size;
}

bool LoadModule(void* hmodule, Module& out) {
    const auto base = reinterpret_cast<uintptr_t>(hmodule);
    uint16_t mz, numSections, optSize, magic;
    uint32_t peOff, signature, stamp, imageSize;
    // "MZ", e_lfanew -> "PE\0\0", the COFF header, then a PE32+ optional header (magic 0x20B).
    if (!Rd(base, mz) || mz != 0x5A4D || !Rd(base + 0x3C, peOff) || !Rd(base + peOff, signature) ||
        signature != 0x4550 || !Rd(base + peOff + 6, numSections) || !Rd(base + peOff + 8, stamp) ||
        !Rd(base + peOff + 0x14, optSize) || !Rd(base + peOff + 0x18, magic) || magic != 0x20B ||
        !Rd(base + peOff + 0x18 + 0x38, imageSize))
        return false;
    out.base = base;
    out.size = imageSize;
    out.stamp = stamp;
    out.sections.clear();
    uintptr_t sec = base + peOff + 0x18 + optSize;
    for (uint16_t i = 0; i < numSections; ++i, sec += 40) {
        char name[9] = {};
        uint32_t vsize, va;
        if (!SafeCopy(name, sec, 8) || !Rd(sec + 8, vsize) || !Rd(sec + 12, va)) return false;
        out.sections.push_back({name, base + va, vsize});
    }
    return true;
}

std::wstring ModulePath(void* hmodule) {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(static_cast<HMODULE>(hmodule), path.data(), static_cast<DWORD>(path.size()));
        if (n == 0) return {};
        if (n < path.size()) {
            path.resize(n);
            return path;
        }
        if (path.size() >= 0x8000) return {};  // longer than any Windows path: give up
        path.resize(path.size() * 2);          // truncated: try a larger buffer
    }
}

std::string ModuleName(void* hmodule) {
    std::wstring path = ModulePath(hmodule);
    return path.empty() ? "?" : Ascii(std::wstring_view(path).substr(path.find_last_of(L"\\/") + 1));
}

std::string ModuleVersion(void* hmodule) {
    auto m = static_cast<HMODULE>(hmodule);
    HRSRC res = FindResourceW(m, MAKEINTRESOURCEW(VS_VERSION_INFO), RT_VERSION);
    HGLOBAL data = res ? LoadResource(m, res) : nullptr;
    const auto* bytes = data ? static_cast<const uint8_t*>(LockResource(data)) : nullptr;
    const DWORD size = bytes ? SizeofResource(m, res) : 0;
    // VS_VERSIONINFO: a header and the key L"VS_VERSION_INFO", then VS_FIXEDFILEINFO on a 4-byte boundary.
    for (DWORD off = 0; off + sizeof(VS_FIXEDFILEINFO) <= size; off += 4) {
        VS_FIXEDFILEINFO fi;
        memcpy(&fi, bytes + off, sizeof fi);
        if (fi.dwSignature != 0xFEEF04BD) continue;
        char v[48];
        snprintf(v, sizeof v, "%u.%u.%u.%u", HIWORD(fi.dwFileVersionMS), LOWORD(fi.dwFileVersionMS),
                 HIWORD(fi.dwFileVersionLS), LOWORD(fi.dwFileVersionLS));
        return v;
    }
    return "?";
}

std::string Ascii(std::wstring_view text) {
    std::string out(text.size(), '?');
    std::transform(text.begin(), text.end(), out.begin(),
                   [](wchar_t c) { return c < 128 ? static_cast<char>(c) : '?'; });
    return out;
}

std::string CodeWhere(uintptr_t a) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(a), &m))
        m = nullptr;
    char b[40];
    snprintf(b, sizeof b, "+%#llx", static_cast<unsigned long long>(m ? a - reinterpret_cast<uintptr_t>(m) : a));
    return (m ? ModuleName(m) : std::string("?")) + b;
}

int CatchFault(const void* info, Fault& out) {
    const EXCEPTION_RECORD* r = static_cast<const EXCEPTION_POINTERS*>(info)->ExceptionRecord;
    out.code = r->ExceptionCode;
    out.at = reinterpret_cast<uintptr_t>(r->ExceptionAddress);
    return EXCEPTION_EXECUTE_HANDLER;
}

void AfterFault(const Fault& f) {
#ifdef _MSC_VER  // the release build (the MinGW one is a check only)
    if (f.code == static_cast<uint32_t>(EXCEPTION_STACK_OVERFLOW)) _resetstkoflw();
#else
    (void)f;
#endif
}

std::string Describe(const Fault& f) {
    char b[24];
    snprintf(b, sizeof b, "exception %#010x", f.code);
    return b + (" at " + CodeWhere(f.at));
}

bool SafeCopy(void* dst, uintptr_t src, size_t n) {
    if (!Plausible(src) || !Plausible(src + n)) return false;
    __try {
        memcpy(dst, reinterpret_cast<const void*>(src), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Pattern text -> bytes, -1 for a wildcard (? or ??); empty if the text holds anything else, so that a stray
// character can neither stall the loop nor become a byte.
static std::vector<int> ParsePattern(const char* text) {
    std::vector<int> out;
    for (const char* p = text; *p;) {
        if (*p == ' ') {
            ++p;
        } else if (*p == '?') {
            out.push_back(-1);
            while (*p == '?') ++p;
        } else {
            char* end;
            unsigned long byte = strtoul(p, &end, 16);
            if (end == p || byte > 0xFF) return {};
            out.push_back(static_cast<int>(byte));
            p = end;
        }
    }
    return out;
}

// The scan of one readable range; a fault stops it (returns what was found so far).
static size_t ScanRange(const uint8_t* p, size_t n, const int* pat, size_t plen, uintptr_t* hits, size_t maxHits) {
    size_t found = 0;
    if (n < plen) return 0;
    __try {
        size_t last = n - plen;
        for (size_t i = 0; i <= last && found < maxHits; ++i) {
            if (pat[0] >= 0) {
                const void* q = memchr(p + i, pat[0], last - i + 1);
                if (!q) break;
                i = static_cast<const uint8_t*>(q) - p;
            }
            size_t k = 1;
            while (k < plen && (pat[k] < 0 || p[i + k] == static_cast<uint8_t>(pat[k]))) ++k;
            if (k == plen) hits[found++] = reinterpret_cast<uintptr_t>(p + i);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return found;
}

static bool Readable(DWORD protect) {
    if (protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    return (protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                       PAGE_EXECUTE_WRITECOPY)) != 0;
}

size_t ReadableBytes(uintptr_t start, size_t n) {
    if (!Plausible(start) || !Plausible(start + n)) return 0;
    const uintptr_t end = start + n;
    uintptr_t a = start;
    while (a < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT ||
            !Readable(mbi.Protect))
            break;
        a = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    }
    return (a < end ? a : end) - start;
}

std::vector<uintptr_t> Scan(uintptr_t start, size_t size, const char* pattern, size_t maxHits) {
    std::vector<int> pat = ParsePattern(pattern);
    if (pat.empty()) return {};  // ScanRange reads pat[0]
    std::vector<uintptr_t> hits(maxHits);
    size_t found = 0;
    uintptr_t end = start + size;
    for (uintptr_t a = start; a < end && found < maxHits;) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof mbi)) break;
        uintptr_t rend = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (rend > end) rend = end;
        if (mbi.State == MEM_COMMIT && Readable(mbi.Protect))
            found += ScanRange(reinterpret_cast<const uint8_t*>(a), rend - a, pat.data(), pat.size(),
                               hits.data() + found, maxHits - found);
        a = rend;
    }
    hits.resize(found);
    return hits;
}

uintptr_t RipTarget(uintptr_t instr, int dispOffset, int length) {
    int32_t disp;
    if (!Rd(instr + dispOffset, disp)) return 0;
    return instr + length + disp;
}

}  // namespace zanzo
