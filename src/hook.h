#pragma once
#include <cstdint>
#include <string>

#include "mem.h"

// ProcessEvent hook by vtable slot: the fighters' class vtable gets our function in its ProcessEvent slot, which
// calls the original. No code byte of the game changes (T8Mods' own hook inside UObject::ProcessEvent still runs).
namespace zanzo::hook {

// Called on the game thread for every ProcessEvent on an object of a hooked class, before the original runs.
using Callback = void (*)(uintptr_t self, uintptr_t function, uintptr_t parms);
void SetCallback(Callback cb);

// Puts our function in `slot` of `vtable` (once per vtable; true if already done). `report` says what happened.
bool HookProcessEvent(const Module& exe, uintptr_t vtable, int slot, std::string& report);
uint64_t Calls();   // hooked ProcessEvent calls so far
uint64_t Faults();  // callback runs stopped by a bad memory access (the game call still ran)

}  // namespace zanzo::hook
