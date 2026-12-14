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

// Reflection lookups (watch thread, once): PlayerNumber's offset, the component classes.
bool Init(std::string& report);
// The live fighter actors (class BP_Character_*_C; not components, not class defaults). Watch thread.
std::vector<Actor> FindActors();

// Game thread, on every hooked ProcessEvent: the actor's PlayerNumber gives its side. A new actor takes a side
// when the one holding it has not ticked for 200 ms (character change, new match).
void OnActorEvent(uintptr_t actor);
bool SideActor(int side, Actor& out);  // any thread

// Watch thread: lists the skeletal mesh components and Wwise components of a side's actor once it changes.
void ScanComponents();
struct Components {
    uintptr_t actor = 0;
    std::vector<uintptr_t> meshes;  // SkeletalMeshComponent or subclass, outer chain up to the actor; MasterMesh first
    uintptr_t ak = 0;               // AkComponent, 0 if none
};
bool SideComponents(int side, Components& out);  // false until scanned for the side's current actor
// Asks the watch thread to list a side's components again (one of them is gone). Any thread.
void RescanComponents(int side);

}  // namespace zanzo::fighters
