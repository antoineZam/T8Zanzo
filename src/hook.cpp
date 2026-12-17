#include "hook.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <mutex>

namespace zanzo::hook {

namespace {

using ProcessEventFn = void(__fastcall*)(void* self, void* function, void* parms);

constexpr int kMax = 16;
uintptr_t g_vtables[kMax], g_entries[kMax];
std::atomic<ProcessEventFn> g_originals[kMax];  // what each slot held: the game's function or another mod's hook
std::atomic<int> g_count{0};
std::atomic<Callback> g_callback{nullptr};
std::atomic<uint64_t> g_calls{0}, g_faults{0};
std::mutex g_installMu;

ProcessEventFn OriginalFor(void* self) {
    uintptr_t vt = RdOr<uintptr_t>(reinterpret_cast<uintptr_t>(self), 0);
    int n = g_count.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        if (g_vtables[i] == vt) return g_originals[i].load(std::memory_order_acquire);
    return g_originals[0].load(std::memory_order_acquire);  // cannot happen: only patched vtables land here
}

// The first fault a callback run met, for the log (MATCH_LEFT): set once, by the game thread.
std::atomic<uint32_t> g_firstCode{0};
std::atomic<uintptr_t> g_firstAt{0};

void RunCallback(Callback cb, void* self, void* function, void* parms) {
    Fault fault;
    __try {
        cb(reinterpret_cast<uintptr_t>(self), reinterpret_cast<uintptr_t>(function),
           reinterpret_cast<uintptr_t>(parms));
    } __except (CatchFault(GetExceptionInformation(), fault)) {
        ++g_faults;
    }
    if (!fault.code) return;
    AfterFault(fault);  // a stack overflow: the guard page back
    if (g_firstCode.load(std::memory_order_relaxed) == 0) {
        g_firstAt.store(fault.at, std::memory_order_relaxed);
        g_firstCode.store(fault.code, std::memory_order_release);
    }
}

// The callback running on this thread: the game calls it makes (ue::Call) can come back through a hooked slot, and
// those go straight to the original.
thread_local int t_inCallback = 0;

// The game thread: the first thread that runs the callback (the fighters' ProcessEvent, from their tick). All the state
// the callback keeps is the game thread's, unsynchronised, and game calls are only made there: a callback on another
// thread is not run (its ProcessEvent still is), only counted.
std::atomic<DWORD> g_gameThread{0};
std::atomic<uint64_t> g_foreign{0};

bool OnGameThread() {
    const DWORD me = GetCurrentThreadId();
    DWORD owner = g_gameThread.load(std::memory_order_relaxed);
    if (owner == me || (owner == 0 && g_gameThread.compare_exchange_strong(owner, me))) return true;
    ++g_foreign;
    return false;
}

void __fastcall Hook(void* self, void* function, void* parms) {
    ProcessEventFn original = OriginalFor(self);
    ++g_calls;
    Callback cb = g_callback.load(std::memory_order_acquire);
    if (cb && t_inCallback == 0 && OnGameThread()) {
        ++t_inCallback;
        RunCallback(cb, self, function, parms);
        --t_inCallback;
    }
    original(self, function, parms);
}

uintptr_t Ours() { return reinterpret_cast<uintptr_t>(&Hook); }

HMODULE ModuleAt(uintptr_t a) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(a), &m))
        return nullptr;
    return m;
}

bool IsCode(uintptr_t a) {
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof mbi)) return false;
    return mbi.State == MEM_COMMIT &&
           (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}

// Code that our hook may call after itself: the game's own function, or another loaded module's hook (never ours:
// that would call itself forever).
bool Callable(const Module& exe, uintptr_t a) {
    if (a == Ours()) return false;
    if (exe.InSection(a, ".text")) return true;
    HMODULE owner = ModuleAt(a);
    return owner && owner != ModuleAt(Ours()) && IsCode(a);
}

}  // namespace

void SetCallback(Callback cb) { g_callback = cb; }
uint64_t Calls() { return g_calls; }
uint64_t Faults() { return g_faults; }
uint64_t Foreign() { return g_foreign; }
uint32_t GameThread() { return g_gameThread; }
std::string FirstFault() {
    const uint32_t code = g_firstCode.load(std::memory_order_acquire);
    return code ? Describe(Fault{code, g_firstAt.load(std::memory_order_relaxed)}) : "";
}

bool HookProcessEvent(const Module& exe, uintptr_t vtable, int slot, std::string& report) {
    std::lock_guard<std::mutex> lock(g_installMu);
    char buf[300];
    uintptr_t entry = VtableEntry(vtable, slot), current;
    int n = g_count.load();
    for (int i = 0; i < n; ++i)
        if (g_vtables[i] == vtable) {
            report = "already hooked";
            return true;
        }
    if (!exe.InSection(vtable, ".rdata") || !Rd(entry, current)) {
        report = "not a vtable of the game exe";
        return false;
    }
    if (!Callable(exe, current)) {
        report = "the slot holds neither the game's code nor another loaded module's (" + CodeWhere(current) + ")";
        return false;
    }
    if (n >= kMax) {
        report = "too many hooked vtables";
        return false;
    }
    // The table entry first (the hook looks the original up there), then the slot.
    g_vtables[n] = vtable;
    g_entries[n] = entry;
    g_originals[n].store(reinterpret_cast<ProcessEventFn>(current), std::memory_order_release);
    g_count.store(n + 1, std::memory_order_release);
    DWORD old;
    if (!VirtualProtect(reinterpret_cast<void*>(entry), 8, PAGE_READWRITE, &old)) {
        g_count.store(n);
        snprintf(buf, sizeof buf, "VirtualProtect failed (error %lu)", GetLastError());
        report = buf;
        return false;
    }
    // Only if the slot still holds what was read: another mod hooking at the same moment is not overwritten.
    void* before = InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(entry),
                                                     reinterpret_cast<void*>(Ours()), reinterpret_cast<void*>(current));
    VirtualProtect(reinterpret_cast<void*>(entry), 8, old, &old);
    if (before != reinterpret_cast<void*>(current)) {
        g_count.store(n);
        report =
            "the slot changed while hooking (now " + CodeWhere(reinterpret_cast<uintptr_t>(before)) + "): not hooked";
        return false;
    }
    if (exe.InSection(current, ".text"))
        snprintf(buf, sizeof buf, "vtable rva %#llx slot %d: original rva %#llx -> ours",
                 static_cast<unsigned long long>(exe.Rva(vtable)), slot,
                 static_cast<unsigned long long>(exe.Rva(current)));
    else
        snprintf(buf, sizeof buf, "vtable rva %#llx slot %d: held by %s -> ours, which calls it",
                 static_cast<unsigned long long>(exe.Rva(vtable)), slot, CodeWhere(current).c_str());
    report = buf;
    return true;
}

std::string SlotModule(const Module& exe, uintptr_t vtable, int slot) {
    uintptr_t current;
    if (!Rd(VtableEntry(vtable, slot), current)) return "?";
    if (exe.InSection(current, ".text")) return "";
    HMODULE m = ModuleAt(current);
    return m ? ModuleName(m) : "?";
}

std::string Lost() {
    std::string out;
    int n = g_count.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i) {
        uintptr_t current;
        if (!Rd(g_entries[i], current) || current == Ours()) continue;
        char b[40];
        snprintf(b, sizeof b, "vtable %#llx", static_cast<unsigned long long>(g_vtables[i]));
        out += std::string(out.empty() ? "" : ", ") + b + " now holds " + CodeWhere(current);
    }
    return out;
}

}  // namespace zanzo::hook
