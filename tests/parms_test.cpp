// A function's parameters set by name, on the layout Zanzo.log gave for GameplayStatics:
// BeginDeferredActorSpawnFromClass (2026-12-14, 144 bytes): each value at its offset once its size, and its type when
// given, match; a wrong name, size or type is refused and kept for the log; ReturnValue read back. Parameters that end
// past the size the function gives are an error from the start.
#include <cstdint>
#include <cstring>
#include <string>

#include "../src/ue.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

struct Transform {  // FTransform with doubles (UE 5): rotation, translation, scale 3D, each 4 doubles (W padding)
    double rotation[4], translation[4], scale[4];
};
static_assert(sizeof(Transform) == 96);

ue::Parms SpawnParms() {
    return ue::Parms({{"WorldContextObject", "ObjectProperty", 0x0, 8},
                      {"ActorClass", "ClassProperty", 0x8, 8},
                      {"SpawnTransform", "StructProperty", 0x10, 96},
                      {"CollisionHandlingOverride", "EnumProperty", 0x70, 1},
                      {"Owner", "ObjectProperty", 0x78, 8},
                      {"TransformScaleMethod", "EnumProperty", 0x80, 1},
                      {"ReturnValue", "ObjectProperty", 0x88, 8}},
                     144);
}

template <class T>
T At(ue::Parms& p, size_t offset) {
    T v;
    memcpy(&v, static_cast<const uint8_t*>(p.Data()) + offset, sizeof v);
    return v;
}

}  // namespace

int wmain() {
    ue::Parms p = SpawnParms();
    bool zeroed = true;
    for (size_t i = 0; i < p.Size(); ++i) zeroed = zeroed && static_cast<const uint8_t*>(p.Data())[i] == 0;
    Check(p.Size() == 144 && zeroed && p.Ok(), "144 zeroed bytes, no error");
    Check(reinterpret_cast<uintptr_t>(p.Data()) % 16 == 0, "the buffer is 16-byte aligned");

    const uintptr_t world = 0x1f4d5a26050, cls = 0x7ff6aaaa0000;
    Check(p.Set("WorldContextObject", world, "ObjectProperty") && At<uintptr_t>(p, 0x0) == world, "an object at 0x0");
    Check(p.Set("ActorClass", cls, "ClassProperty") && At<uintptr_t>(p, 0x8) == cls, "a class at 0x8");
    Transform t{};
    t.rotation[3] = 1.0;
    t.translation[0] = 120.5;
    t.scale[0] = t.scale[1] = t.scale[2] = 1.0;
    Check(p.Set("SpawnTransform", t, "StructProperty") && At<double>(p, 0x10 + 32) == 120.5,
          "a 96-byte transform at 0x10");
    Check(p.Set("CollisionHandlingOverride", uint8_t{1}) && At<uint8_t>(p, 0x70) == 1, "an enum byte at 0x70");
    Check(p.Ok(), "no error so far");

    Check(!p.Set("Owner", uint32_t{7}) && At<uintptr_t>(p, 0x78) == 0, "a 4-byte value for an 8-byte one: refused");
    Check(!p.Set("Nope", world), "an unknown name: refused");
    Check(!p.Set("WorldContextObject", world, "StructProperty"), "the wrong type: refused");
    Check(!p.Ok() && p.Errors().find("Owner: 4 bytes given, 8 expected") != std::string::npos &&
              p.Errors().find("Nope: no such parameter") != std::string::npos &&
              p.Errors().find("WorldContextObject: ObjectProperty, not StructProperty") != std::string::npos,
          "the refusals kept for the log: " + p.Errors());

    const uintptr_t spawned = 0x1f5ebeb7080;
    memcpy(static_cast<uint8_t*>(p.Data()) + 0x88, &spawned, sizeof spawned);  // what the call writes back
    uintptr_t got = 0;
    Check(p.Get("ReturnValue", got) && got == spawned, "ReturnValue read back");
    uint32_t small = 0;
    Check(!p.Get("ReturnValue", small), "read back with the wrong size: refused");

    // Parameters past the size the function gives (its layout moved in an update): the game would write its return
    // value or an out parameter past the buffer. An error from the start, whatever is set.
    ue::Parms bad({{"Far", "ObjectProperty", 0x90, 8}}, 0x94);
    Check(!bad.Ok() && bad.Errors() == "(parameters): they end at 152 bytes, past the function's 148",
          "parameters ending past the function's size: not Ok from the start: " + bad.Errors());
    Check(!bad.Set("Far", world) && bad.Errors().find("outside the 148-byte buffer") != std::string::npos,
          "and a value past the buffer refused: " + bad.Errors());
    ue::Parms odd({{"Neg", "IntProperty", -4, 4}, {"Empty", "StructProperty", 0, 0}}, 16);
    Check(!odd.Ok() && odd.Errors() == "Neg: at offset -4, 4 bytes; Empty: at offset 0, 0 bytes",
          "a parameter at a negative offset or of no size: an error: " + odd.Errors());
    ue::Parms exact({{"Last", "ObjectProperty", 0x8, 8}}, 0x10);
    Check(exact.Ok(), "parameters ending at the function's size exactly: fine (the real layouts above too)");

    ue::Parms none = ue::Parms::For(0);
    Check(none.Size() == 0 && !none.Ok() && !none.Set("Owner", world), "no function: an empty buffer, an error");
    return testing::Verdict();
}
