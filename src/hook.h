#pragma once
#include <cstdint>
#include <string>

#include "mem.h"

// ProcessEvent hook by vtable slot: the fighters' class vtable gets our function in its ProcessEvent slot, which
// calls the original. No code byte of the game changes (T8Mods' own hook inside UObject::ProcessEvent still runs).
// The slot may already hold another mod's hook (MishimaSparks puts its own in the same slot): ours then calls it,
// and it calls the game's function.
namespace zanzo::hook {

// Called for every ProcessEvent on an object of a hooked class, before the original runs, on the game thread: the first
// thread that runs it (on any other, only the original runs, counted by Foreign). Not while it already runs on the
// thread: a ProcessEvent it causes (a game function it calls) only runs the original.
using Callback = void (*)(uintptr_t self, uintptr_t function, uintptr_t parms);
void SetCallback(Callback cb);

// Puts our function in `slot` of `vtable` (once per vtable; true if already done). What the slot held is called
// after ours: the game's function, or another loaded module's hook. `report` says what happened.
bool HookProcessEvent(const Module& exe, uintptr_t vtable, int slot, std::string& report);
// The file name of the module whose code `slot` of `vtable` holds now: "" for the game exe, "?" if unknown.
std::string SlotModule(const Module& exe, uintptr_t vtable, int slot);
// The hooked slots that no longer hold our function (another mod wrote over it), described; "" if none.
std::string Lost();
uint64_t Calls();   // hooked ProcessEvent calls so far
uint64_t Faults();  // callback runs stopped by a fault (a bad memory access...: the game call still ran)
// The first of them: "exception 0xc0000005 at Zanzo.asi+0x1a2b0", "" if none. A stack overflow is caught too, and the
// thread gets its guard page back (a later one is caught as well).
std::string FirstFault();
// Hooked calls on another thread than the game thread (the first one that ran the callback): their callback not run.
uint64_t Foreign();
uint32_t GameThread();  // its id, 0 before the first callback

}  // namespace zanzo::hook
