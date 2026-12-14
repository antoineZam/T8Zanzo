#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Which fighter actor (BP_Character_XXX_C) plays which side, and its components. The player structs of the
// battle root are TEKKEN data, not Unreal objects; the actor carries the side in PolarisCharacterActor's
// reflected property PlayerNumber (0 = P1, 1 = P2; Practice keeps a third fighter actor with 2).
namespace zanzo::fighters {

struct Actor {
    uintptr_t obj = 0;
    std::string name, cls;
};

// Reflection lookups (watch thread, once): PlayerNumber's offset, the skeletal mesh component class.
bool Init(std::string& report);
// The live fighter actors (class BP_Character_*_C; not components, not class defaults). Watch thread.
std::vector<Actor> FindActors();

// Game thread, on every hooked ProcessEvent: the actor's PlayerNumber gives its side. A new actor takes a side
// when the one holding it has not ticked for 200 ms (character change, new match).
void OnActorEvent(uintptr_t actor);

// Watch thread: logs the skeletal mesh components of a side's actor (body and costume parts) once it changes, each
// with its mesh asset, the mesh it takes its pose from and how it is animated, then the meshes of other actors
// attached to it (customisation items): what an afterimage has to copy.
void ScanComponents();

}  // namespace zanzo::fighters
