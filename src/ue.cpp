#include "ue.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>

#include "format.h"

namespace zanzo::ue {

Engine E;

namespace {

constexpr int kMaxFields = 4096;  // properties of one struct, class or function: more means a list that loops
std::vector<uintptr_t> g_objectCandidates, g_nameCandidates;  // by votes, most first

std::string Hex(uintptr_t v) {
    char b[24];
    snprintf(b, sizeof b, "%#llx", Ull(v));
    return b;
}

// Distinct rip-relative targets of a pattern's hits, most frequent first, with their counts in `votes`.
std::vector<uintptr_t> Vote(const Module& exe, const char* pattern, int dispOffset, int length, intptr_t adjust,
                            std::string& votes) {
    const Section* text = exe.Find(".text");
    std::map<uintptr_t, int> count;
    if (text)
        for (uintptr_t hit : Scan(text->start, text->size, pattern, 512)) {
            uintptr_t t = RipTarget(hit, dispOffset, length);
            if (exe.Contains(t)) ++count[t + adjust];
        }
    std::vector<std::pair<int, uintptr_t>> sorted;
    sorted.reserve(count.size());
    for (auto& kv : count) sorted.push_back({kv.second, kv.first});
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<uintptr_t> out;
    for (auto& s : sorted) {
        out.push_back(s.second);
        if (out.size() <= 4) votes += " rva " + Hex(exe.Rva(s.second)) + " x" + std::to_string(s.first);
    }
    return out;
}

// FNamePool candidate: entry 0 is "None" and the next one "ByteProperty". Sets the header's length shift.
bool CheckNames(uintptr_t pool, int& shift) {
    uintptr_t block0;
    uint16_t hdr;
    char text[16] = {};
    if (!Rd(pool + 0x10, block0) || !Rd(block0, hdr) || !SafeCopy(text, block0 + 2, 4) || memcmp(text, "None", 4) != 0)
        return false;
    for (int s : {6, 1}) {
        if ((hdr >> s) != 4 || (hdr & 1)) continue;
        uint16_t hdr2;
        if (!Rd(block0 + 6, hdr2) || (hdr2 >> s) != 12 || !SafeCopy(text, block0 + 8, 12) ||
            memcmp(text, "ByteProperty", 12) != 0)
            continue;
        shift = s;
        return true;
    }
    return false;
}

// FUObjectArray candidate: FChunkedFixedUObjectArray at +0x10 is consistent and holds objects.
bool CheckObjects(uintptr_t arr, int& itemSize, std::string& why) {
    uintptr_t chunks;
    int32_t maxEl, numEl, maxChunks, numChunks;
    if (!Rd(arr + 0x10, chunks) || !Rd(arr + 0x20, maxEl) || !Rd(arr + 0x24, numEl) || !Rd(arr + 0x28, maxChunks) ||
        !Rd(arr + 0x2C, numChunks)) {
        why = "unreadable";
        return false;
    }
    if (numEl < 1000 || maxEl < numEl || numChunks != (numEl + 0xFFFF) / 0x10000 ||
        maxChunks != (maxEl + 0xFFFF) / 0x10000 || !Plausible(chunks)) {
        why = "not filled yet (num " + std::to_string(numEl) + ")";
        return false;
    }
    uintptr_t chunk0;
    if (!Rd(chunks, chunk0)) {
        why = "chunk 0 unreadable";
        return false;
    }
    for (int size : {0x18, 0x10, 0x20}) {  // FUObjectItem: Object, Flags, ClusterRootIndex, SerialNumber (+ stats)
        int good = 0;
        for (int i = 1; i <= 32; ++i) {
            uintptr_t obj;
            int32_t idx;
            if (Rd(chunk0 + static_cast<uintptr_t>(i) * size, obj) && Rd(obj + kObjIndex, idx) && idx == i) ++good;
        }
        if (good >= 30) {
            itemSize = size;
            return true;
        }
    }
    why = "objects' InternalIndex does not match any FUObjectItem size";
    return false;
}

bool IsIdentifier(const std::string& s) {
    if (s.empty() || s.size() > 128) return false;
    for (char c : s)
        if (!(isalnum(static_cast<unsigned char>(c)) || c == '_')) return false;
    return true;
}

}  // namespace

bool FindGlobals(const Module& exe, std::string& report) {
    std::string vo, vn;
    // FUObjectArray::IndexToObject: mov rax,[ObjObjects.Objects]; mov rcx,[rax+rcx*8]; lea rax,[rcx+rdx*8]
    g_objectCandidates = Vote(exe, "48 8B 05 ?? ?? ?? ?? 48 8B 0C C8 48 8D 04 D1", 3, 7, -0x10, vo);
    // FNamePool singleton: lea rcx,[NamePoolData]; call FNamePool::FNamePool; mov byte [bNamePoolInitialized],1
    g_nameCandidates = Vote(exe, "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? C6 05 ?? ?? ?? ?? 01", 3, 7, 0, vn);
    report = "GUObjectArray candidates:" + (vo.empty() ? std::string(" none") : vo) +
             " | FNamePool candidates:" + (vn.empty() ? std::string(" none") : vn);
    return !g_objectCandidates.empty() && !g_nameCandidates.empty();
}

bool Ready(std::string& report) {
    if (!E.names)
        for (uintptr_t c : g_nameCandidates)
            if (CheckNames(c, E.nameLenShift)) {
                E.names = c;
                break;
            }
    std::string why = "no candidate";
    if (E.names && !E.objects)
        for (uintptr_t c : g_objectCandidates)
            if (CheckObjects(c, E.itemSize, why)) {
                E.objects = c;
                break;
            }
    report = std::string("names ") + (E.names ? "ok" : "not ready") + ", objects " + (E.objects ? "ok" : why);
    return E.names && E.objects;
}

int32_t NumObjects() { return E.objects ? RdOr<int32_t>(E.objects + 0x24, 0) : 0; }

uintptr_t ObjectAt(int32_t index) {
    if (!E.objects || index < 0) return 0;
    uintptr_t chunks = RdOr<uintptr_t>(E.objects + 0x10, 0);
    uintptr_t chunk = RdOr<uintptr_t>(chunks + static_cast<uintptr_t>(index / 0x10000) * 8, 0);
    if (!chunk) return 0;
    return RdOr<uintptr_t>(chunk + static_cast<uintptr_t>(index % 0x10000) * E.itemSize, 0);
}

bool NameOf(uint32_t comparisonIndex, uint32_t number, std::string& out) {
    uint32_t block = comparisonIndex >> 16, offset = (comparisonIndex & 0xFFFF) * 2;
    uintptr_t blockPtr;
    uint16_t hdr;
    if (!E.names || block >= 8192 || !Rd(E.names + 0x10 + static_cast<uintptr_t>(block) * 8, blockPtr) ||
        !Rd(blockPtr + offset, hdr))
        return false;
    uint32_t len = hdr >> E.nameLenShift;
    if (len == 0 || len > 1024) return false;
    if (hdr & 1) {  // wide entry
        std::wstring w(len, L'\0');
        if (!SafeCopy(w.data(), blockPtr + offset + 2, size_t{len} * 2)) return false;
        out.clear();
        for (wchar_t c : w) out.push_back(c < 128 ? static_cast<char>(c) : '?');
    } else {
        out.resize(len);
        if (!SafeCopy(out.data(), blockPtr + offset + 2, len)) return false;
    }
    if (number) out += "_" + std::to_string(number - 1);
    return true;
}

bool FindName(const char* text, FName& out) {
    if (!E.names) return false;
    const size_t kBlockBytes = 0x20000;  // FNameEntryAllocator: 64 Ki entries with a 2-byte stride per block
    const size_t want = strlen(text);
    const uint32_t current = RdOr<uint32_t>(E.names + 0x8, ~0U), cursor = RdOr<uint32_t>(E.names + 0xC, 0);
    if (current >= 8192) return false;
    std::vector<uint8_t> block(kBlockBytes);
    for (uint32_t b = 0; b <= current; ++b) {
        const uintptr_t base = RdOr<uintptr_t>(E.names + 0x10 + static_cast<uintptr_t>(b) * 8, 0);
        const size_t limit = b == current ? cursor : kBlockBytes;
        if (!base || limit > kBlockBytes || !SafeCopy(block.data(), base, limit)) continue;
        for (size_t off = 0; off + 2 <= limit;) {
            uint16_t hdr;
            memcpy(&hdr, &block[off], 2);
            const uint32_t len = hdr >> E.nameLenShift;
            if (!len) break;  // the rest of the block is unused
            const bool wide = hdr & 1;
            const size_t bytes = size_t{len} * (wide ? 2 : 1);
            if (!wide && len == want && off + 2 + bytes <= limit &&
                _strnicmp(reinterpret_cast<const char*>(&block[off + 2]), text, len) == 0) {
                out.comparisonIndex = (b << 16) | static_cast<uint32_t>(off >> 1);
                out.number = 0;
                return true;
            }
            off = (off + 2 + bytes + 1) & ~size_t{1};
        }
    }
    return false;
}

std::string ObjName(uintptr_t obj) {
    uint32_t name[2];
    std::string s;
    if (!SafeCopy(name, obj + kObjName, 8) || !NameOf(name[0], name[1], s)) return "";
    return s;
}

std::string ClassName(uintptr_t obj) { return ObjName(RdOr<uintptr_t>(obj + kObjClass, 0)); }

std::string PathName(uintptr_t obj) {
    std::vector<uintptr_t> chain;  // obj, its outer, ... the package
    for (uintptr_t o = obj; o && chain.size() < 32; o = RdOr<uintptr_t>(o + kObjOuter, 0)) chain.push_back(o);
    std::string out;
    for (size_t k = chain.size(); k-- > 0;) {
        if (k + 1 < chain.size()) {
            uintptr_t outer = chain[k + 1];
            bool outerIsPackage = ClassName(outer) == "Package";
            bool outerOuterIsPackage = k + 2 < chain.size() && ClassName(chain[k + 2]) == "Package";
            out += (!outerIsPackage && outerOuterIsPackage) ? ':' : '.';
        }
        out += ObjName(chain[k]);
    }
    return out;
}

std::vector<uintptr_t> FindObjects(const std::vector<std::string>& paths) {
    std::vector<uintptr_t> found(paths.size(), 0);
    std::vector<std::string> leaves;
    leaves.reserve(paths.size());
    for (const std::string& p : paths) leaves.push_back(p.substr(p.find_last_of(".:") + 1));
    size_t left = paths.size();
    ForEachObject([&](uintptr_t obj) {
        std::string name = ObjName(obj);
        for (size_t k = 0; k < paths.size(); ++k)
            if (!found[k] && name == leaves[k] && PathName(obj) == paths[k]) {
                found[k] = obj;
                --left;
            }
        return left > 0;
    });
    return found;
}

bool FindProcessEvent(const Module& exe, std::string& report) {
    uintptr_t cdo = FindObjects({"/Script/CoreUObject.Default__Object"})[0];
    uintptr_t vt;
    if (!cdo || !Rd(cdo, vt) || !exe.InSection(vt, ".rdata")) {
        report = "Default__Object or its vtable not found";
        return false;
    }
    // ProcessEvent tests Function->FunctionFlags & FUNC_Native (0x400), then & FUNC_HasOutParms (0x400000).
    for (int slot = 0; slot < 200; ++slot) {
        uintptr_t f;
        if (!Rd(VtableEntry(vt, slot), f) || !exe.InSection(f, ".text")) break;
        if (!Scan(f, 0x400, "F7 ?? B0 00 00 00 00 04 00 00", 1).empty() &&
            !Scan(f, 0xF00, "F7 ?? B0 00 00 00 00 00 40 00", 1).empty()) {
            E.peSlot = slot;
            E.processEvent = f;
            report = "vtable slot " + std::to_string(slot) + " (offset " + Hex(VtableEntry(0, slot)) + "), rva " +
                     Hex(exe.Rva(f));
            return true;
        }
    }
    report = "no vtable slot of Default__Object looks like ProcessEvent";
    return false;
}

bool FindFieldLayout(uintptr_t func, const char* firstParam, std::string& report) {
    uintptr_t field;
    if (!Rd(func + kStructChildProps, field) || !Plausible(field)) {
        report = "no ChildProperties at +0x50";
        return false;
    }
    struct Layout {
        int next, name, elem, offset;
    };
    // UE 5.0-5.2 (FFieldVariant = pointer + bool), then UE 5.3+ (FFieldVariant = one pointer)
    for (Layout l : {Layout{0x20, 0x28, 0x3C, 0x4C}, Layout{0x18, 0x20, 0x34, 0x44}}) {
        uint32_t name[2];
        std::string s;
        if (SafeCopy(name, field + l.name, 8) && NameOf(name[0], name[1], s) && s == firstParam) {
            E.fieldNext = l.next;
            E.fieldName = l.name;
            E.propElemSize = l.elem;
            E.propOffset = l.offset;
            report = "FField Next " + Hex(l.next) + ", Name " + Hex(l.name) + ", FProperty ElementSize " + Hex(l.elem) +
                     ", Offset " + Hex(l.offset);
            return true;
        }
    }
    report = std::string("first parameter is not ") + firstParam + " in any known FField layout";
    return false;
}

std::vector<Param> Params(uintptr_t func) {
    std::vector<Param> out;
    if (!E.fieldName) return out;
    uintptr_t f = RdOr<uintptr_t>(func + kStructChildProps, 0);
    // A class can declare well over 64 properties (seen in game: PrimitiveComponent's CustomPrimitiveData lies past
    // them); the guard only stops a list that loops.
    for (int guard = 0; Plausible(f) && guard < kMaxFields; ++guard, f = RdOr<uintptr_t>(f + E.fieldNext, 0)) {
        Param p;
        uint32_t name[2], typeName[2];
        uintptr_t cls = RdOr<uintptr_t>(f + 0x08, 0);  // FFieldClass*, its FName first
        if (!SafeCopy(name, f + E.fieldName, 8) || !NameOf(name[0], name[1], p.name) || !IsIdentifier(p.name)) break;
        if (SafeCopy(typeName, cls, 8)) NameOf(typeName[0], typeName[1], p.type);
        p.offset = RdOr<int32_t>(f + E.propOffset, -1);
        p.size = RdOr<int32_t>(f + E.propElemSize, -1);
        out.push_back(p);
    }
    return out;
}

int ParamOffset(uintptr_t func, const char* name) {
    for (const Param& p : Params(func))
        if (p.name == name) return p.offset;
    return -1;
}

Layout::Layout(std::vector<Param> params, size_t size) : params_(std::move(params)), size_(size), read_(true) {
    // The game writes the return value and the out parameters where reflection puts them, whatever the size of the
    // buffer: parameters that end past the size the function gives (a layout that moved in an update) are refused, so
    // the function is never called with them.
    size_t end = 0;
    for (const Param& p : params_) {
        if (p.offset < 0 || p.size <= 0) {
            Fail(p.name.c_str(), "at offset " + std::to_string(p.offset) + ", " + std::to_string(p.size) + " bytes");
            continue;
        }
        end = std::max(end, static_cast<size_t>(p.offset) + static_cast<size_t>(p.size));
    }
    if (end > size)
        Fail("(parameters)",
             "they end at " + std::to_string(end) + " bytes, past the function's " + std::to_string(size));
    if (size > kMaxParmsSize)
        Fail("(parameters)",
             std::to_string(size) + " bytes, more than the " + std::to_string(kMaxParmsSize) + " a call holds");
}

Layout Layout::For(uintptr_t func) {
    if (!func) {
        Layout none({}, 0);
        none.Fail("(function)", "not found");
        return none;
    }
    return {Params(func), RdOr<uint16_t>(func + kFuncParmsSize, 0)};
}

const Param* Layout::Find(const char* name) const {
    for (const Param& p : params_)
        if (p.name == name) return &p;
    return nullptr;
}

void Layout::Fail(const char* name, const std::string& why) {
    error_ += std::string(error_.empty() ? "" : "; ") + name + ": " + why;
}

Parms::Parms(const Layout& layout) noexcept
    : layout_(&layout), size_(layout.Size() <= kMaxParmsSize ? layout.Size() : 0) {
    memset(buf_, 0, size_);
}

std::string Parms::Errors() const {
    const std::string layout = layout_->Error();
    return layout.empty() || errors_.empty() ? layout + errors_ : layout + "; " + errors_;
}

void Parms::Fail(const char* name, const std::string& why) {
    errors_ += std::string(errors_.empty() ? "" : "; ") + name + ": " + why;
}

bool Parms::Put(const char* name, const void* src, size_t size, const char* type) {
    const Param* p = layout_->Find(name);
    if (!p) {
        Fail(name, "no such parameter");
        return false;
    }
    if (static_cast<size_t>(p->size) != size) {
        Fail(name, std::to_string(size) + " bytes given, " + std::to_string(p->size) + " expected");
        return false;
    }
    if (type && p->type != type) {
        Fail(name, p->type + ", not " + type);
        return false;
    }
    if (p->offset < 0 || static_cast<size_t>(p->offset) + size > size_) {
        Fail(name, "outside the " + std::to_string(size_) + "-byte buffer");
        return false;
    }
    memcpy(buf_ + p->offset, src, size);
    return true;
}

bool Parms::Take(const char* name, void* dst, size_t size) const {
    const Param* p = layout_->Find(name);
    if (!p || static_cast<size_t>(p->size) != size || p->offset < 0 || static_cast<size_t>(p->offset) + size > size_)
        return false;
    memcpy(dst, buf_ + p->offset, size);
    return true;
}

bool Parms::CopyFrom(const char* name, const Parms& from, const char* fromName, const char* type) {
    const Param* src = from.layout_->Find(fromName);
    if (!src || src->offset < 0 || src->size <= 0 ||
        static_cast<size_t>(src->offset) + static_cast<size_t>(src->size) > from.size_) {
        Fail(name, std::string("no ") + fromName + " to copy");
        return false;
    }
    return Put(name, from.buf_ + src->offset, static_cast<size_t>(src->size), type);
}

bool IsA(uintptr_t obj, uintptr_t cls) {
    uintptr_t c = RdOr<uintptr_t>(obj + kObjClass, 0);
    for (int i = 0; c && i < 32; ++i, c = RdOr<uintptr_t>(c + kStructSuper, 0))
        if (c == cls) return true;
    return false;
}

bool IsLiveObject(uintptr_t obj) {
    int32_t idx;
    // The index bounded by the array's count first: a stale or garbage one would read past the chunk table.
    return Plausible(obj) && Rd(obj + kObjIndex, idx) && idx >= 0 && idx < NumObjects() && ObjectAt(idx) == obj;
}

namespace {

constexpr int32_t kRootSet = 1 << 30;  // EInternalObjectFlags::RootSet
constexpr int kItemFlags = 8;          // FUObjectItem: Object, then Flags

// The FUObjectItem of a live object (0 if none): where ObjectAt reads it.
uintptr_t ItemOf(uintptr_t obj) {
    if (!IsLiveObject(obj) || E.itemSize < 0x10) return 0;
    const int32_t index = RdOr<int32_t>(obj + kObjIndex, -1);
    const uintptr_t chunks = RdOr<uintptr_t>(E.objects + 0x10, 0);
    const uintptr_t chunk = RdOr<uintptr_t>(chunks + static_cast<uintptr_t>(index / 0x10000) * 8, 0);
    const uintptr_t item = chunk ? chunk + static_cast<uintptr_t>(index % 0x10000) * E.itemSize : 0;
    return item && RdOr<uintptr_t>(item, 0) == obj ? item : 0;
}

bool OrFlags(uintptr_t at, int32_t bits) {
    __try {
        InterlockedOr(reinterpret_cast<volatile LONG*>(at), bits);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

using ProcessEventFn = void(__fastcall*)(uintptr_t obj, uintptr_t func, void* parms);

bool CallRaw(ProcessEventFn pe, uintptr_t obj, uintptr_t func, void* parms, Fault& fault) {
    __try {
        pe(obj, func, parms);
        return true;
    } __except (CatchFault(GetExceptionInformation(), fault)) {
        return false;
    }
}

}  // namespace

bool AddToRoot(uintptr_t obj) {
    const uintptr_t item = ItemOf(obj);
    return item && OrFlags(item + kItemFlags, kRootSet);
}

bool IsRooted(uintptr_t obj) {
    const uintptr_t item = ItemOf(obj);
    return item && (RdOr<int32_t>(item + kItemFlags, 0) & kRootSet) != 0;
}

bool Call(uintptr_t obj, uintptr_t func, void* parms, Fault* fault) {
    if (!E.processEvent || !obj || !func) return false;
    Fault f;
    if (CallRaw(reinterpret_cast<ProcessEventFn>(E.processEvent), obj, func, parms, f)) return true;
    AfterFault(f);  // a stack overflow: the guard page back
    if (fault) *fault = f;
    return false;
}

}  // namespace zanzo::ue
