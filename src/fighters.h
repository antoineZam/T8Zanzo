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
// The live fighter actors: objects of PolarisCharacterActor (BP_Character_XXX_C), not class defaults. Other classes
// take the BP_Character_ prefix and are not fighters (BP_Character_DropItem_C, seen in game with its own vtable):
// hooked, they would have PlayerNumber read where they have no such field. Empty if the class is not found. Watch
// thread.
std::vector<Actor> FindActors();

// What tells two actors apart: the address, and the index and name the engine gave the object. The game can build a
// new actor where a destroyed one was (seen between character select and the match): same address, new object.
struct Identity {
    uintptr_t obj = 0;
    int32_t index = -1;  // InternalIndex
    uint64_t name = 0;   // FName: comparison index and number
    bool operator==(const Identity&) const = default;
};

// The actor holding a side. Another actor takes the side when the holder has not ticked for kHoldMs (character
// change, new match), or at once when it was built at the holder's address (the holder is gone).
class Holder {
   public:
    static constexpr uint64_t kHoldMs = 200;
    enum class Seen : uint8_t { Holder, Busy, Taken };
    Seen See(const Identity& id, uint64_t nowMs);
    uintptr_t Obj() const { return id_.obj; }

   private:
    Identity id_;
    uint64_t lastSeen_ = 0;
};

// Game thread, on every hooked ProcessEvent: the actor's PlayerNumber gives its side, a Holder per side who holds it.
void OnActorEvent(uintptr_t actor);
// Game thread: the actor holding the side, 0 if none yet.
uintptr_t Holding(int side);

// What a copy takes from a side's fighter (J1): its actor, its MasterMesh and that mesh's asset, the costume parts
// whose pose follows the MasterMesh (leader pose) and the rigid pieces (static meshes: glasses, a sword on the back),
// with their assets. Parts with a pose of their own (a braid, glasses that fall) and held items are not in it yet.
struct Look {
    struct Part {
        uintptr_t component = 0, asset = 0;
    };
    uintptr_t actor = 0, body = 0, bodyAsset = 0;
    std::vector<Part> parts, rigid;
};
// Any thread: the side's Look as ScanComponents last saw it; false if not known yet.
bool LookOf(int side, Look& out);

// Watch thread: logs the skeletal mesh components of a side's actor (body and costume parts) once it changes, each
// with its mesh asset, the mesh it takes its pose from and how it is animated, then the meshes of other actors
// attached to it (customisation items): what an afterimage has to copy.
void ScanComponents();
// Watch thread, at the start of a match: both sides' components again at the next ScanComponents (an actor taken at
// character select may still have been building its costume parts).
void RescanAll();

}  // namespace zanzo::fighters
