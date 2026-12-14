#pragma once
#include <string>
#include <vector>

// The Unreal classes, functions and properties Zanzo is going to use, milestone by milestone. tools/check_names.py
// reads this list from needs.cpp to look for the names in the game exe on disk; LogInventory looks for them in the
// running game (reflection) and logs each one, with a function's parameters.
namespace zanzo::needs {

struct Need {
    const char* path;  // /Script/Engine.Actor (class), ...Actor:AddComponentByClass (function), ...Actor@RootComponent
                       // (property)
    const char* milestone;  // J1 ... J4: when Zanzo starts calling or reading it
    bool optional;          // a fallback or a nicety: its absence changes no plan
    const char* use;        // what it is for
    const char* alt;        // another path that does the same job (older or newer engine name), or nullptr
};
const std::vector<Need>& All();

// Watch thread, once the FField layout is known: one UNREAL line per need, then UNREAL_INVENTORY with the count.
// True when every required need, or its alternative, is there.
bool LogInventory(std::string& summary);

}  // namespace zanzo::needs
