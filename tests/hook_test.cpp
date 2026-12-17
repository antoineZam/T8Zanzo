// Checks the vtable-slot hook on fake vtables in this exe's .rdata: the call goes through our hook, the callback
// sees the object and the function, the original still runs, and a second install is refused as "already hooked".
// A slot holding another module's code (another mod's hook) is chained after ours; a slot holding data is refused;
// a slot holding our own hook is refused; a slot written over by another mod is reported as lost. A call that comes
// back through the slot while the callback runs (a game function it calls) runs the original only. A fault is kept for
// the log, a stack overflow survived twice; a call on another thread than the first that ran the callback runs the
// original only.
#include <windows.h>

#include <cstdio>
#include <string>
#include <thread>

#include "../src/hook.h"
#include "../src/mem.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

int g_originalRuns = 0, g_callbackRuns = 0;
uintptr_t g_seenSelf = 0, g_seenFn = 0, g_seenCbParms = 0;
void* g_seenParms = nullptr;

void __fastcall Original(void* self, void* fn, void* parms) {
    (void)self;
    (void)fn;
    g_seenParms = parms;
    ++g_originalRuns;
}
void __fastcall Other(void* /*self*/, void* /*function*/, void* /*parms*/) {}

using Fn = void(__fastcall*)(void*, void*, void*);
extern const Fn kVtable[3];
const Fn kVtable[3] = {&Other, &Original, &Other};  // const: placed in .rdata
extern const Fn kForeign[2];
const Fn kForeign[2] = {&Other, nullptr};  // slot 1: another module's code, set in main
extern const uintptr_t kData[2];
const uintptr_t kData[2] = {1, 2};  // not zero: kept in .rdata; slot 1: data, set in main
extern const Fn kCopy[2];
const Fn kCopy[2] = {&Other, &Other};  // slot 1: our hook, copied there in main

void WriteSlot(uintptr_t table, int slot, uintptr_t value) {
    auto* entry = reinterpret_cast<uintptr_t*>(VtableEntry(table, slot));
    DWORD old;
    VirtualProtect(entry, 8, PAGE_READWRITE, &old);
    *reinterpret_cast<volatile uintptr_t*>(entry) = value;
    VirtualProtect(entry, 8, old, &old);
}

struct Object {
    const Fn* vtable;
};

void Callback(uintptr_t self, uintptr_t fn, uintptr_t parms) {
    ++g_callbackRuns;
    g_seenSelf = self;
    g_seenFn = fn;
    g_seenCbParms = parms;
}

void CallSlot1(Object* o, void* fn, void* parms) {
    Fn f = *reinterpret_cast<Fn const volatile*>(&o->vtable[1]);
    f(o, fn, parms);
}

// Deeper and deeper until the stack overflows (4 KiB a call, a stack of 1 MiB).
volatile int g_depth = 0;
__declspec(noinline) int Deep(int n) {
    volatile char pad[4096];
    pad[0] = static_cast<char>(n);
    g_depth = n;
    return n >= 0 ? Deep(n + 1) + pad[0] : 0;
}

}  // namespace

int wmain() {
    Module self;
    LoadModule(GetModuleHandleW(nullptr), self);
    Object obj{kVtable};
    Check(self.InSection(reinterpret_cast<uintptr_t>(kVtable), ".rdata"), "fake vtable is in .rdata");

    hook::SetCallback(&Callback);
    std::string r;
    bool installed = hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(kVtable), 1, r);
    Check(installed, "install: " + r);
    const Fn volatile* live = kVtable;
    Check(live[0] == &Other && live[2] == &Other, "neighbour slots unchanged");
    Check(*reinterpret_cast<Fn const volatile*>(&kVtable[1]) != &Original, "slot 1 replaced");

    int parms = 7;
    CallSlot1(&obj, reinterpret_cast<void*>(0x1234), &parms);
    Check(g_callbackRuns == 1 && g_seenSelf == reinterpret_cast<uintptr_t>(&obj) && g_seenFn == 0x1234 &&
              g_seenCbParms == reinterpret_cast<uintptr_t>(&parms),
          "callback ran with the object, the function and the parameters");
    Check(g_originalRuns == 1 && g_seenParms == &parms, "original ran with the parameters");
    Check(hook::Calls() == 1 && hook::Faults() == 0, "one call counted, no fault");

    Check(hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(kVtable), 1, r) && r == "already hooked",
          "second install: already hooked");
    CallSlot1(&obj, nullptr, nullptr);
    Check(g_callbackRuns == 2 && g_originalRuns == 2, "still one hook after the second install");

    // A callback whose game call comes back through the hooked slot (as a ProcessEvent it causes on a fighter): the
    // call that comes back runs the original only, not the callback again.
    hook::SetCallback([](uintptr_t self, uintptr_t, uintptr_t) {
        ++g_callbackRuns;
        CallSlot1(reinterpret_cast<Object*>(self), nullptr, nullptr);
    });
    CallSlot1(&obj, nullptr, nullptr);
    Check(g_callbackRuns == 3 && g_originalRuns == 4, "a call from the callback back through the slot: original only");
    CallSlot1(&obj, nullptr, nullptr);
    Check(g_callbackRuns == 4 && g_originalRuns == 6, "the next call runs the callback again");

    hook::SetCallback([](uintptr_t, uintptr_t, uintptr_t) { *reinterpret_cast<volatile int*>(0x10) = 1; });  // faults
    CallSlot1(&obj, nullptr, nullptr);
    Check(g_originalRuns == 7 && hook::Faults() == 1, "a faulting callback is stopped, the original still runs");
    const std::string first = hook::FirstFault();
    Check(first.rfind("exception 0xc0000005 at hook_test.exe+0x", 0) == 0, "the fault kept for the log: " + first);
    hook::SetCallback(&Callback);
    CallSlot1(&obj, nullptr, nullptr);
    Check(g_callbackRuns == 5, "after a fault, the callback runs again");

    // A stack overflow in the callback: stopped, and the thread's stack guard given back, so that a second one is
    // stopped too (without it, the second would end the process: this test would not finish).
    hook::SetCallback([](uintptr_t, uintptr_t, uintptr_t) { Deep(0); });
    CallSlot1(&obj, nullptr, nullptr);
    const int depth = g_depth;
    CallSlot1(&obj, nullptr, nullptr);
    Check(g_originalRuns == 10 && hook::Faults() == 3 && depth > 100 && hook::FirstFault() == first,
          "two stack overflows in a row stopped (" + std::to_string(depth) +
              " calls deep), the original still runs, the first fault still the one kept");
    hook::SetCallback(&Callback);
    CallSlot1(&obj, nullptr, nullptr);
    Check(g_callbackRuns == 6 && g_originalRuns == 11, "and the callback runs again");

    // The callback on another thread than the first one that ran it (the game thread): not run, the original is.
    Check(hook::GameThread() == GetCurrentThreadId() && hook::Foreign() == 0, "the game thread: the first to run it");
    std::thread([&obj] { CallSlot1(&obj, nullptr, nullptr); }).join();
    Check(g_callbackRuns == 6 && g_originalRuns == 12 && hook::Foreign() == 1 &&
              hook::GameThread() == GetCurrentThreadId(),
          "a call on another thread: the original only, counted as foreign, the game thread kept");
    CallSlot1(&obj, nullptr, nullptr);
    Check(g_callbackRuns == 7 && g_originalRuns == 13, "back on the game thread: the callback runs");

    int stack = 0;
    bool refused = !hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(&stack), 0, r);
    Check(refused, "refused off .rdata: " + r);

    // A slot that already holds our hook (copied from a hooked vtable): refused, ours would call itself forever.
    uintptr_t ours = *reinterpret_cast<uintptr_t const volatile*>(&kVtable[1]);
    WriteSlot(reinterpret_cast<uintptr_t>(kCopy), 1, ours);
    Check(!hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(kCopy), 1, r),
          "our own hook in the slot refused: " + r);

    Check(hook::Lost().empty(), "nothing lost");
    WriteSlot(reinterpret_cast<uintptr_t>(kVtable), 1,
              reinterpret_cast<uintptr_t>(&Other));  // another mod writes its own hook over ours
    std::string lost = hook::Lost();
    Check(!lost.empty(), "written over: lost:" + lost);

    // Another mod's hook (here: code of kernel32) in the slot: ours goes in front of it.
    uintptr_t foreign = reinterpret_cast<uintptr_t>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Sleep"));
    WriteSlot(reinterpret_cast<uintptr_t>(kForeign), 1, foreign);
    std::string held = hook::SlotModule(self, reinterpret_cast<uintptr_t>(kForeign), 1);
    Check(_stricmp(held.c_str(), "kernel32.dll") == 0, "slot module before: " + held);
    bool chained = hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(kForeign), 1, r);
    Check(chained && r.find("held by") != std::string::npos, "another module's code: " + r);
    Check(*reinterpret_cast<uintptr_t const volatile*>(&kForeign[1]) != foreign, "its slot now holds ours");
    Check(hook::SlotModule(self, reinterpret_cast<uintptr_t>(kVtable), 1).empty(),
          "slot module of the game's code: \"\"");

    WriteSlot(reinterpret_cast<uintptr_t>(kData), 1, reinterpret_cast<uintptr_t>(&kData[0]));  // data, not code
    bool onData = hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(kData), 1, r);
    Check(!onData, "data in the slot refused: " + r);
    return testing::Verdict();
}
