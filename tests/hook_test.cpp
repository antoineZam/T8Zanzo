// Checks the vtable-slot hook on fake vtables in this exe's .rdata: the call goes through our hook, the callback
// sees the object and the function, the original still runs, and a second install is refused as "already hooked".
// A slot holding another module's code (another mod's hook) is chained after ours; a slot holding data is refused;
// a slot holding our own hook is refused; a slot written over by another mod is reported as lost.
#include <windows.h>

#include <cstdio>
#include <string>

#include "../src/hook.h"
#include "../src/mem.h"

using namespace zanzo;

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

}  // namespace

int wmain() {
    Module self;
    LoadModule(GetModuleHandleW(nullptr), self);
    Object obj{kVtable};
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        fails += !ok;
    };
    check(self.InSection(reinterpret_cast<uintptr_t>(kVtable), ".rdata"), "fake vtable is in .rdata");

    hook::SetCallback(&Callback);
    std::string r;
    bool installed = hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(kVtable), 1, r);
    check(installed, ("install: " + r).c_str());
    const Fn volatile* live = kVtable;
    check(live[0] == &Other && live[2] == &Other, "neighbour slots unchanged");
    check(*reinterpret_cast<Fn const volatile*>(&kVtable[1]) != &Original, "slot 1 replaced");

    int parms = 7;
    CallSlot1(&obj, reinterpret_cast<void*>(0x1234), &parms);
    check(g_callbackRuns == 1 && g_seenSelf == reinterpret_cast<uintptr_t>(&obj) && g_seenFn == 0x1234 &&
              g_seenCbParms == reinterpret_cast<uintptr_t>(&parms),
          "callback ran with the object, the function and the parameters");
    check(g_originalRuns == 1 && g_seenParms == &parms, "original ran with the parameters");
    check(hook::Calls() == 1 && hook::Faults() == 0, "one call counted, no fault");

    check(hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(kVtable), 1, r) && r == "already hooked",
          "second install: already hooked");
    CallSlot1(&obj, nullptr, nullptr);
    check(g_callbackRuns == 2 && g_originalRuns == 2, "still one hook after the second install");

    hook::SetCallback([](uintptr_t, uintptr_t, uintptr_t) { *reinterpret_cast<volatile int*>(0x10) = 1; });  // faults
    CallSlot1(&obj, nullptr, nullptr);
    check(g_originalRuns == 3 && hook::Faults() == 1, "a faulting callback is stopped, the original still runs");

    int stack = 0;
    bool refused = !hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(&stack), 0, r);
    check(refused, ("refused off .rdata: " + r).c_str());

    // A slot that already holds our hook (copied from a hooked vtable): refused, ours would call itself forever.
    uintptr_t ours = *reinterpret_cast<uintptr_t const volatile*>(&kVtable[1]);
    WriteSlot(reinterpret_cast<uintptr_t>(kCopy), 1, ours);
    check(!hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(kCopy), 1, r),
          ("our own hook in the slot refused: " + r).c_str());

    check(hook::Lost().empty(), "nothing lost");
    WriteSlot(reinterpret_cast<uintptr_t>(kVtable), 1,
              reinterpret_cast<uintptr_t>(&Other));  // another mod writes its own hook over ours
    std::string lost = hook::Lost();
    check(!lost.empty(), ("written over: lost:" + lost).c_str());

    // Another mod's hook (here: code of kernel32) in the slot: ours goes in front of it.
    uintptr_t foreign = reinterpret_cast<uintptr_t>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Sleep"));
    WriteSlot(reinterpret_cast<uintptr_t>(kForeign), 1, foreign);
    std::string held = hook::SlotModule(self, reinterpret_cast<uintptr_t>(kForeign), 1);
    check(_stricmp(held.c_str(), "kernel32.dll") == 0, ("slot module before: " + held).c_str());
    bool chained = hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(kForeign), 1, r);
    check(chained && r.find("held by") != std::string::npos, ("another module's code: " + r).c_str());
    check(*reinterpret_cast<uintptr_t const volatile*>(&kForeign[1]) != foreign, "its slot now holds ours");
    check(hook::SlotModule(self, reinterpret_cast<uintptr_t>(kVtable), 1).empty(),
          "slot module of the game's code: \"\"");

    WriteSlot(reinterpret_cast<uintptr_t>(kData), 1, reinterpret_cast<uintptr_t>(&kData[0]));  // data, not code
    check(!hook::HookProcessEvent(self, reinterpret_cast<uintptr_t>(kData), 1, r),
          ("data in the slot refused: " + r).c_str());
    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
