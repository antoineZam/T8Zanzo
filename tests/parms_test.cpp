// A function's parameters set by name, on the layout Zanzo.log gave for GameplayStatics:
// BeginDeferredActorSpawnFromClass (2026-12-14, 144 bytes): each value at its offset once its size, and its type when
// given, match; a wrong name, size or type is refused and kept for the log; ReturnValue read back. Parameters that end
// past the size the function gives, or a size over what a call holds, are an error of the layout from the start. Each
// call's parameters are its own (setting one leaves the others and the layout as they are), and making, setting and
// reading them allocates nothing. A struct is copied whole from one call's parameters into another's when its size
// and type match.
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

#include "../src/ue.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

// Every allocation of the program, counted.
static int g_allocations = 0;
void* operator new(size_t n) {
    ++g_allocations;
    if (void* p = malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t /*n*/) noexcept { free(p); }

namespace {

struct Transform {  // FTransform with doubles (UE 5): rotation, translation, scale 3D, each 4 doubles (W padding)
    double rotation[4], translation[4], scale[4];
};
static_assert(sizeof(Transform) == 96);

const ue::Layout& Spawn() {
    static const ue::Layout layout({{"WorldContextObject", "ObjectProperty", 0x0, 8},
                                    {"ActorClass", "ClassProperty", 0x8, 8},
                                    {"SpawnTransform", "StructProperty", 0x10, 96},
                                    {"CollisionHandlingOverride", "EnumProperty", 0x70, 1},
                                    {"Owner", "ObjectProperty", 0x78, 8},
                                    {"TransformScaleMethod", "EnumProperty", 0x80, 1},
                                    {"ReturnValue", "ObjectProperty", 0x88, 8}},
                                   144);
    return layout;
}

template <class T>
T At(ue::Parms& p, size_t offset) {
    T v;
    memcpy(&v, static_cast<const uint8_t*>(p.Data()) + offset, sizeof v);
    return v;
}

}  // namespace

int wmain() {
    Check(Spawn().Ok() && Spawn().Size() == 144 && Spawn().Error().empty(), "the layout: 144 bytes, no error");
    ue::Parms p(Spawn());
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

    // Each call's own: another on the same layout is zeroed, a copy changed leaves the one it was copied from.
    ue::Parms other(Spawn());
    ue::Parms copy = p;
    Check(copy.Set("ActorClass", uintptr_t{7}) && At<uintptr_t>(p, 0x8) == cls && At<uintptr_t>(other, 0x0) == 0 &&
              At<uintptr_t>(copy, 0x0) == world,
          "another call's parameters are zeroed; a copy set leaves the first as it was");

    Check(!p.Set("Owner", uint32_t{7}) && At<uintptr_t>(p, 0x78) == 0, "a 4-byte value for an 8-byte one: refused");
    Check(!p.Set("Nope", world), "an unknown name: refused");
    Check(!p.Set("WorldContextObject", world, "StructProperty"), "the wrong type: refused");
    Check(!p.Ok() && p.Errors().find("Owner: 4 bytes given, 8 expected") != std::string::npos &&
              p.Errors().find("Nope: no such parameter") != std::string::npos &&
              p.Errors().find("WorldContextObject: ObjectProperty, not StructProperty") != std::string::npos,
          "the refusals kept for the log: " + p.Errors());
    Check(Spawn().Ok() && ue::Parms(Spawn()).Ok(), "the layout keeps no refusal of a call");

    const uintptr_t spawned = 0x1f5ebeb7080;
    memcpy(static_cast<uint8_t*>(p.Data()) + 0x88, &spawned, sizeof spawned);  // what the call writes back
    uintptr_t got = 0;
    Check(p.Get("ReturnValue", got) && got == spawned, "ReturnValue read back");
    uint32_t small = 0;
    Check(!p.Get("ReturnValue", small), "read back with the wrong size: refused");

    // What a frame's calls do with their parameters (K2_SetWorldTransform's names are longer than a short string's
    // 15 characters): no allocation.
    const ue::Layout place({{"NewTransform", "StructProperty", 0x0, 96},
                            {"bSweep", "BoolProperty", 0x60, 1},
                            {"SweepHitResult", "StructProperty", 0x68, 232},
                            {"bTeleport", "BoolProperty", 0x150, 1}},
                           337);
    const int before = g_allocations;
    for (int call = 0; call < 100; ++call) {
        ue::Parms c(place);
        c.Set("NewTransform", t, "StructProperty");
        c.Set("bSweep", false, "BoolProperty");
        c.Set("bTeleport", true, "BoolProperty");
        uintptr_t back = 0;
        ue::Parms s(Spawn());
        s.Set("WorldContextObject", world, "ObjectProperty");
        s.Get("ReturnValue", back);
    }
    const int made = g_allocations - before;  // before the message, which allocates
    Check(made == 0, "200 calls' parameters made, set and read: " + std::to_string(made) + " allocation(s)");

    // Parameters past the size the function gives (its layout moved in an update): the game would write its return
    // value or an out parameter past the buffer. An error from the start, whatever is set.
    const ue::Layout bad({{"Far", "ObjectProperty", 0x90, 8}}, 0x94);
    ue::Parms onBad(bad);
    Check(!bad.Ok() && bad.Error() == "(parameters): they end at 152 bytes, past the function's 148" && !onBad.Ok(),
          "parameters ending past the function's size: the layout and its calls not Ok: " + bad.Error());
    Check(!onBad.Set("Far", world) && onBad.Errors().find("outside the 148-byte buffer") != std::string::npos,
          "and a value past the buffer refused: " + onBad.Errors());
    const ue::Layout odd({{"Neg", "IntProperty", -4, 4}, {"Empty", "StructProperty", 0, 0}}, 16);
    Check(!odd.Ok() && odd.Error() == "Neg: at offset -4, 4 bytes; Empty: at offset 0, 0 bytes",
          "a parameter at a negative offset or of no size: an error: " + odd.Error());
    const ue::Layout exact({{"Last", "ObjectProperty", 0x8, 8}}, 0x10);
    Check(exact.Ok(), "parameters ending at the function's size exactly: fine (the real layouts above too)");
    const ue::Layout huge({{"Big", "StructProperty", 0x0, 600}}, 600);
    ue::Parms onHuge(huge);
    Check(!huge.Ok() && huge.Error() == "(parameters): 600 bytes, more than the 512 a call holds" &&
              onHuge.Size() == 0 && !onHuge.Ok(),
          "a function taking more than a call holds: an error, no buffer: " + huge.Error());

    // A struct of the size reflection gives, copied whole from one call's return value to the next call's parameter
    // (ghost_base_path: MakeSoftObjectPath's FSoftObjectPath into Conv_SoftObjPathToSoftObjRef, 32 bytes on UE 5.1+).
    const ue::Layout make({{"PathString", "StrProperty", 0x0, 16}, {"ReturnValue", "StructProperty", 0x10, 32}}, 0x30);
    const ue::Layout conv(
        {{"SoftObjectPath", "StructProperty", 0x0, 32}, {"ReturnValue", "SoftObjectProperty", 0x20, 40}}, 0x48);
    const ue::Layout shorter({{"SoftObjectPath", "StructProperty", 0x0, 24}}, 0x18);
    ue::Parms returned(make), into(conv), wrongSize(shorter);
    uint8_t path[32];
    for (size_t i = 0; i < sizeof path; ++i) path[i] = static_cast<uint8_t>(i + 1);
    memcpy(static_cast<uint8_t*>(returned.Data()) + 0x10, path, sizeof path);  // what the call wrote back
    Check(into.CopyFrom("SoftObjectPath", returned, "ReturnValue", "StructProperty") && into.Ok() &&
              memcmp(into.Data(), path, sizeof path) == 0 && At<uint64_t>(into, 0x20) == 0,
          "a 32-byte struct copied from a return value into the next call, the rest left as it was");
    Check(!wrongSize.CopyFrom("SoftObjectPath", returned, "ReturnValue") &&
              wrongSize.Errors() == "SoftObjectPath: 32 bytes given, 24 expected",
          "into a parameter of another size: refused: " + wrongSize.Errors());
    ue::Parms typed(conv);
    Check(!typed.CopyFrom("SoftObjectPath", returned, "ReturnValue", "SoftObjectProperty") &&
              typed.Errors() == "SoftObjectPath: StructProperty, not SoftObjectProperty",
          "of another type than the one asked: refused: " + typed.Errors());
    ue::Parms absent(conv);
    Check(!absent.CopyFrom("SoftObjectPath", returned, "Nothing") &&
              absent.Errors() == "SoftObjectPath: no Nothing to copy",
          "from a parameter the other call does not have: refused: " + absent.Errors());

    const ue::Layout none = ue::Layout::For(0), unread;
    ue::Parms onNone(none);
    Check(none.Size() == 0 && !none.Ok() && !onNone.Set("Owner", world) && !unread.Ok() &&
              unread.Error() == "(layout): not read",
          "no function, or a layout not read: an error, an empty buffer");
    return testing::Verdict();
}
