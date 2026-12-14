#include "hook.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <mutex>

namespace zanzo::hook {

namespace {

using ProcessEventFn = void(__fastcall*)(void* self, void* function, void* parms);

struct Patched {
    uintptr_t vtable;
    ProcessEventFn original;
};
constexpr int kMax = 16;
Patched g_patched[kMax];
std::atomic<int> g_count{0};
std::atomic<Callback> g_callback{nullptr};
std::atomic<uint64_t> g_calls{0}, g_faults{0};
std::mutex g_installMu;

ProcessEventFn OriginalFor(void* self) {
    uintptr_t vt = RdOr<uintptr_t>(reinterpret_cast<uintptr_t>(self), 0);
    int n = g_count.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        if (g_patched[i].vtable == vt) return g_patched[i].original;
    return g_patched[0].original;  // cannot happen: only objects using a patched vtable land here
}

void RunCallback(Callback cb, void* self, void* function, void* parms) {
    __try {
        cb(reinterpret_cast<uintptr_t>(self), reinterpret_cast<uintptr_t>(function), reinterpret_cast<uintptr_t>(parms));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++g_faults;
    }
}

void __fastcall Hook(void* self, void* function, void* parms) {
    ProcessEventFn original = OriginalFor(self);
    ++g_calls;
    if (Callback cb = g_callback.load(std::memory_order_acquire)) RunCallback(cb, self, function, parms);
    original(self, function, parms);
}

}  // namespace

void SetCallback(Callback cb) { g_callback = cb; }
uint64_t Calls() { return g_calls; }
uint64_t Faults() { return g_faults; }

bool HookProcessEvent(const Module& exe, uintptr_t vtable, int slot, std::string& report) {
    std::lock_guard<std::mutex> lock(g_installMu);
    char buf[200];
    uintptr_t entry = vtable + slot * 8, current;
    int n = g_count.load();
    for (int i = 0; i < n; ++i)
        if (g_patched[i].vtable == vtable) {
            report = "already hooked";
            return true;
        }
    if (!exe.InSection(vtable, ".rdata") || !Rd(entry, current) || !exe.InSection(current, ".text")) {
        report = "not a vtable of the game exe";
        return false;
    }
    if (n >= kMax) {
        report = "too many hooked vtables";
        return false;
    }
    // The table entry first (the hook looks the original up there), then the slot.
    g_patched[n] = {vtable, reinterpret_cast<ProcessEventFn>(current)};
    g_count.store(n + 1, std::memory_order_release);
    DWORD old;
    if (!VirtualProtect(reinterpret_cast<void*>(entry), 8, PAGE_READWRITE, &old)) {
        g_count.store(n);
        snprintf(buf, sizeof buf, "VirtualProtect failed (error %lu)", GetLastError());
        report = buf;
        return false;
    }
    InterlockedExchangePointer(reinterpret_cast<void**>(entry), reinterpret_cast<void*>(&Hook));
    VirtualProtect(reinterpret_cast<void*>(entry), 8, old, &old);
    snprintf(buf, sizeof buf, "vtable rva %#llx slot %d: original rva %#llx -> ours",
             static_cast<unsigned long long>(exe.Rva(vtable)), slot, static_cast<unsigned long long>(exe.Rva(current)));
    report = buf;
    return true;
}

}  // namespace zanzo::hook
