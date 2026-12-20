#include "ghosts.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "assets.h"
#include "echo.h"
#include "evade.h"
#include "fighters.h"
#include "format.h"
#include "log.h"
#include "materials.h"
#include "mem.h"
#include "mist.h"
#include "settings.h"
#include "ticks.h"
#include "ue.h"

namespace zanzo::ghosts {

namespace {

// FTransform of UE 5 (doubles, vectorized as the 96 bytes of the parameters say): rotation quaternion, translation,
// scale, 4 doubles each. Only ever copied into and out of a call's parameters, whose buffer has the 16-byte alignment
// the engine wants (ue::Parms): kept in a copy of the ring, it needs no more than a double's.
struct Transform {
    double rotation[4], translation[4], scale[4];
};
static_assert(sizeof(Transform) == 96);
constexpr Transform kIdentity{{0, 0, 0, 1}, {0, 0, 0, 0}, {1, 1, 1, 0}};

constexpr uint8_t kAlwaysSpawn = 1;       // ESpawnActorCollisionHandlingMethod::AlwaysSpawn
constexpr uint8_t kMultiplyWithRoot = 1;  // ESpawnActorScaleMethod::MultiplyWithRoot, the functions' default
constexpr uint8_t kNoCollision = 0;       // ECollisionEnabled::NoCollision
constexpr uint8_t kSnapToTarget = 2;      // EAttachmentRule::SnapToTarget
constexpr uint64_t kNoName = 0;           // FName NAME_None (no socket, no object name)
// The ghost material (J2) is a MaterialInstanceDynamic on a base the game draws on animated meshes (the effect
// materials are not built for them: tried in game, drawn grey and opaque). Which base, and the names of its colour,
// opacity and other parameters, come from Zanzo.ini (ghost_base, ghost_*_params, ghost_scalars): see GhostLook.
struct LinearColor {
    float r, g, b, a;
};
constexpr int kRing = echo::Slots(echo::kMaxDelay);  // copies a side can have: ghost_delay + 1
constexpr size_t kMaxParts = 8;                      // costume parts per copy (seen in game: 4 to 5 follow the body)
constexpr size_t kMaxRigid = 4;          // rigid pieces per copy (seen in game: 2 to 3: glasses, accessories)
constexpr int32_t kMaxCustomData = 256;  // floats of one component's custom data: more is not plausible
constexpr int kMaxHosts = 3;             // hosts spawned in one match before giving up

// A game function: found once by the watch thread with its parameters' layout, on which the game thread builds each
// call's parameters (ue::Parms: on the stack, no allocation).
// An optional one may be missing (func 0): what it does is then skipped.
struct Fn {
    const char* path;
    uintptr_t func = 0;
    ue::Layout layout;  // set by Init (a static initialised without allocating: it cannot throw)
    bool optional = false;
    const char* Name() const { return strrchr(path, ':') + 1; }
};
Fn g_spawn{"/Script/Engine.GameplayStatics:BeginDeferredActorSpawnFromClass"};
Fn g_finish{"/Script/Engine.GameplayStatics:FinishSpawningActor"};
Fn g_addComponent{"/Script/Engine.Actor:AddComponentByClass"};
Fn g_copyPose{"/Script/Engine.PoseableMeshComponent:CopyPoseFromSkeletalComponent"};
Fn g_setAsset{"/Script/Engine.SkinnedMeshComponent:SetSkinnedAssetAndUpdate"};
Fn g_setLeader{"/Script/Engine.SkinnedMeshComponent:SetLeaderPoseComponent"};
Fn g_getWorld{"/Script/Engine.SceneComponent:K2_GetComponentToWorld"};
Fn g_setWorld{"/Script/Engine.SceneComponent:K2_SetWorldTransform"};
Fn g_attach{"/Script/Engine.SceneComponent:K2_AttachToComponent"};
Fn g_setVisibility{"/Script/Engine.SceneComponent:SetVisibility"};
Fn g_castShadow{"/Script/Engine.PrimitiveComponent:SetCastShadow"};
Fn g_collision{"/Script/Engine.PrimitiveComponent:SetCollisionEnabled"};
Fn g_numMaterials{"/Script/Engine.PrimitiveComponent:GetNumMaterials"};
Fn g_getMaterial{"/Script/Engine.PrimitiveComponent:GetMaterial"};
Fn g_setMaterial{"/Script/Engine.PrimitiveComponent:SetMaterial"};
Fn g_setCustomData{"/Script/Engine.PrimitiveComponent:SetCustomPrimitiveDataFloat"};
Fn g_setDefaultCustomData{.path = "/Script/Engine.PrimitiveComponent:SetDefaultCustomPrimitiveDataFloat",
                          .optional = true};
Fn g_setStaticMesh{"/Script/Engine.StaticMeshComponent:SetStaticMesh"};
Fn g_createMid{"/Script/Engine.KismetMaterialLibrary:CreateDynamicMaterialInstance"};
Fn g_setScalar{"/Script/Engine.MaterialInstanceDynamic:SetScalarParameterValue"};
Fn g_setVector{"/Script/Engine.MaterialInstanceDynamic:SetVectorParameterValue"};
// Black mist (M2): the mist's image in the base's texture parameters. Without it the ghost keeps the base's textures.
Fn g_setTexture{.path = "/Script/Engine.MaterialInstanceDynamic:SetTextureParameterValue", .optional = true};
Fn* const kFns[] = {
    &g_spawn,        &g_finish,      &g_addComponent, &g_copyPose,      &g_setAsset,      &g_setLeader,
    &g_getWorld,     &g_setWorld,    &g_attach,       &g_setVisibility, &g_castShadow,    &g_collision,
    &g_numMaterials, &g_getMaterial, &g_setMaterial,  &g_setCustomData, &g_setStaticMesh, &g_setDefaultCustomData,
    &g_createMid,    &g_setScalar,   &g_setVector,    &g_setTexture};

// Written by Init before g_ready; read by the game thread after it.
uintptr_t g_statics, g_actorClass, g_sceneClass, g_poseableClass, g_staticMeshClass, g_materialStatics;

// The ghost material as the settings name it: its base, found among the loaded materials, and its parameters, found
// in the name pool (a name is there once a loaded material has it). Resolved on the watch thread (both searches read
// the whole object array or name pool), read by the game thread.
struct GhostLook {
    const settings::Settings* settings = nullptr;  // what it was resolved from
    // The first of ghost_base's names that is loaded (0: none is): a base that fades and comes with one fighter only
    // (Clive's) can be followed by one every match loads.
    uintptr_t base = 0;
    std::string baseName;
    int baseNumber = 0;  // its number in the log's MAT_ lines, 0 if it has none
    std::vector<ue::FName> colors, opacities;
    std::vector<std::pair<ue::FName, float>> scalars;
    // Black mist (M2): the texture parameters given the mist's image (ghost_texture_params; * = every one the base and
    // its parents bind), by name and FName, and the scalars scrolled each frame with their speed
    // (ghost_texture_scroll).
    std::vector<std::pair<std::string, ue::FName>> textures;
    std::vector<std::pair<ue::FName, float>> scrolls;
    std::string report;  // for the log (GHOST_PARAMS)
};
std::atomic<const GhostLook*> g_look{nullptr};
std::mutex g_lookMu;                              // ResolveLook
std::vector<std::unique_ptr<GhostLook>> g_looks;  // every look published, kept alive for the game thread
int g_overridesOffset = -1;                       // MeshComponent.OverrideMaterials (for the log)
int g_customDataOffset = -1;                      // PrimitiveComponent.CustomPrimitiveData: the defaults
int g_customDataInternalOffset = -1;              // PrimitiveComponent.CustomPrimitiveDataInternal: the values in use
constexpr int32_t kMaxSlots = 64;                 // material slots of one mesh: more is not plausible
std::atomic<bool> g_ready{false};
std::atomic<uint32_t> g_match{0};                              // +1 at each match start
std::atomic<bool> g_running{false};                            // from a match start to leaving the match
std::atomic<uint64_t> g_echoes{0}, g_shown{0}, g_failures{0};  // shown: the echoes seen (an evade, or every step)
// How the poses of the echoes seen went, frame by frame (echo::Cadence), added when each echo ends.
std::atomic<uint64_t> g_fresh{0}, g_waiting{0};
// The evade rule's cues that did something to an echo, by kind: the reveals that showed it (at the anticipated EVADE,
// at the verdict), the cancels that faded it out.
std::atomic<uint64_t> g_cued[evade::kCueKinds] = {};
constexpr const char* kSide[2] = {"P1", "P2"};

// ---- game thread only -------------------------------------------------------------------------------------------
uint64_t g_calls = 0;  // game calls made (Run), to count those of a frame

// One copy of a side's ring: a body, the costume parts following its pose, the rigid pieces. Where its fighter was when
// it took its pose is kept, and it is put there only when it is to be shown: most copies never are (a hidden echo's).
struct Copy {
    uintptr_t body = 0, parts[kMaxParts] = {}, rigid[kMaxRigid] = {};
    uintptr_t bodyAsset = 0, partAssets[kMaxParts] = {}, rigidAssets[kMaxRigid] = {};
    uintptr_t applied = 0;  // the material on every slot (the side's ghost material), 0 for the fighter's own
    uint32_t ready = 0;     // the side's echo it was made ready for (meshes and materials), 0: none
    Transform at{}, rigidAt[kMaxRigid] = {};  // the body's and each rigid piece's place at its last pose
    bool rigidKnown[kMaxRigid] = {};          // that piece's original was there to read
    bool placed = false;                      // put there since
};
struct Side {
    Copy ring[kRing];
    int made = 0;  // copies of the ring made in this host
    // The ring is made a copy a frame (GrowOne): from how many copies, in how many frames, its game calls and the
    // longest frame's build in ticks, for the log once it has as many copies as ghost_delay asks (GHOST_HOST).
    int grownFrom = 0, grownFrames = 0;
    uint64_t grownCalls = 0, grownLongest = 0;
    int visible = -1;        // the copy the game shows (Sync makes it the echo's), -1: none
    echo::Echo echo;         // the side's echo: one at a time, a step starts it again
    evade::StepWatch steps;  // when the side's step began: a new one starts the echo
    uint32_t echoes = 0;     // echoes started in this match (the one a copy was made ready for)
    fighters::Look look;     // the fighter's meshes at the echo's start
    // The side's ghost material (a MID on the chosen parent), shared by its copies: their fade is one parameter a
    // frame. A new look (an ini save, a match start) gets a new MID, so a parameter left out of the ini since is not
    // kept at the value it was given.
    uintptr_t mid = 0, midParent = 0;
    const GhostLook* midLook = nullptr;
    bool ghost = false;  // this echo wears it (and fades); otherwise the fighter's own materials
    float opacity = 0;   // at the echo's start
    float lit = 0;       // the opacity its parameters were last set to
    // Game calls of the echo, for the log: at its start, at most in a frame while its copies get ready (their first
    // write: meshes, materials), at most in a frame after; and the time of each (ticks): its start's, its longest
    // frame's while the copies get ready and after (the most calls and the longest time may be two frames).
    uint64_t startCalls = 0, readyCalls = 0, maxCalls = 0;
    uint64_t startTicks = 0, readyTicks = 0, maxTicks = 0;
    bool materialsLogged = false;  // GHOST_MATERIALS written for this side in this match
    std::string lookLogged;        // the ghost_material and ghost_base last said in the log (GHOST_LOOK)
    // Black mist (M2): the side's new frames in this match (the mist's clock: it flows on from one echo to the next),
    // the flipbook image its MID holds (SIZE_MAX: none set), the frame its scroll was last set at.
    uint64_t ticks = 0, scrolledAt = UINT64_MAX;
    size_t flipShown = SIZE_MAX;
};
struct State {
    uint32_t match = 0;
    bool off = false;  // a call failed: nothing more in this match
    int hosts = 0;
    uintptr_t host = 0;
    Side sides[2];
};
State g;

void LogEcho(const Side& side, int s, const char* why);

// The side's echo ends now (the copies off, the fighter gone, the mod switched off): what it did in the log; Sync
// hides its copy.
void EndEcho(Side& side, int s, const char* why) {
    if (!side.echo.On()) return;
    side.echo.Stop();
    LogEcho(side, s, why);
}

ue::Parms VisibilityParms(bool visible) {
    ue::Parms p(g_setVisibility.layout);
    p.Set("bNewVisibility", visible, "BoolProperty");
    p.Set("bPropagateToChildren", true, "BoolProperty");
    return p;
}

// The copies are off for the match: the echoes end, so that nothing is held on screen nor counted as shown (STATS
// TIME), and the copies shown are hidden as far as can be, by a call made past Run, its result ignored. Not after a
// fault inside the engine: another call there could find it in the state the fault left.
bool Fail(const char* what, const std::string& why, bool faulted = false) {
    if (!g.off) Log("GHOST_OFF %s: %s (no copy until the next match)", what, why.c_str());
    g.off = true;
    ++g_failures;
    for (int s = 0; s < 2; ++s) {
        Side& side = g.sides[s];
        const int shown = std::exchange(side.visible, -1);
        if (shown >= 0 && !faulted) {
            ue::Parms p = VisibilityParms(false);
            const uintptr_t body = side.ring[shown].body;
            if (p.Ok() && ue::IsLiveObject(body)) ue::Call(body, g_setVisibility.func, p.Data());
        }
        EndEcho(side, s,
                faulted ? "the copies are off (a game call faulted: its copy may stay on screen)"
                        : "the copies are off (a game call failed)");
    }
    return false;
}

bool Run(const Fn& fn, uintptr_t obj, ue::Parms& p) {
    if (g.off) return false;
    ++g_calls;
    if (!p.Ok()) return Fail(fn.Name(), p.Errors());
    if (!ue::IsLiveObject(obj)) return Fail(fn.Name(), "the object is gone");
    if (Fault f; !ue::Call(obj, fn.func, p.Data(), &f))
        return Fail(fn.Name(), f.code ? "the call faulted: " + Describe(f) : "nothing to call", f.code != 0);
    return true;
}

// A call with one parameter.
template <class T>
bool Run1(const Fn& fn, uintptr_t obj, const char* name, const T& value) {
    ue::Parms p(fn.layout);
    p.Set(name, value);
    return Run(fn, obj, p);
}

bool SetVisible(uintptr_t c, bool visible) {
    ue::Parms p = VisibilityParms(visible);
    return Run(g_setVisibility, c, p);
}

// No shadow, no collision, hidden.
bool Quiet(uintptr_t c) {
    return Run1(g_castShadow, c, "NewCastShadow", false) && Run1(g_collision, c, "NewType", kNoCollision) &&
           SetVisible(c, false);
}

bool SetAsset(uintptr_t c, uintptr_t asset) {
    ue::Parms p(g_setAsset.layout);
    p.Set("NewMesh", asset, "ObjectProperty");
    p.Set("bReinitPose", true, "BoolProperty");
    return Run(g_setAsset, c, p);
}

bool Follow(uintptr_t part, uintptr_t body) {
    ue::Parms p(g_setLeader.layout);
    p.Set("NewLeaderBoneComponent", body, "ObjectProperty");
    p.Set("bForceUpdate", true, "BoolProperty");
    p.Set("bInFollowerShouldTickPose", false, "BoolProperty");
    return Run(g_setLeader, part, p);
}

bool Attach(uintptr_t part, uintptr_t body) {
    ue::Parms p(g_attach.layout);
    p.Set("Parent", body, "ObjectProperty");
    p.Set("SocketName", kNoName, "NameProperty");
    p.Set("LocationRule", kSnapToTarget, "EnumProperty");
    p.Set("RotationRule", kSnapToTarget, "EnumProperty");
    p.Set("ScaleRule", kSnapToTarget, "EnumProperty");
    p.Set("bWeldSimulatedBodies", false, "BoolProperty");
    return Run(g_attach, part, p);
}

bool WorldOf(uintptr_t c, Transform& out) {
    ue::Parms p(g_getWorld.layout);
    if (!Run(g_getWorld, c, p)) return false;
    return p.Get("ReturnValue", out) || Fail(g_getWorld.Name(), "no transform");
}

bool PlaceAt(uintptr_t c, const Transform& t) {
    ue::Parms p(g_setWorld.layout);
    p.Set("NewTransform", t, "StructProperty");
    p.Set("bSweep", false, "BoolProperty");
    p.Set("bTeleport", true, "BoolProperty");
    return Run(g_setWorld, c, p);
}

uintptr_t AddComponent(uintptr_t cls, bool manualAttachment) {
    ue::Parms p(g_addComponent.layout);
    p.Set("Class", cls, "ClassProperty");
    p.Set("bManualAttachment", manualAttachment, "BoolProperty");
    p.Set("RelativeTransform", kIdentity, "StructProperty");
    p.Set("bDeferredFinish", false, "BoolProperty");
    uintptr_t c = 0;
    if (!Run(g_addComponent, g.host, p)) return 0;
    if (!p.Get("ReturnValue", c) || !c) Fail(g_addComponent.Name(), "no component");
    return g.off ? 0 : c;
}

// A copy of the ring, unattached (it is put where its fighter was), its parts attached to it and following its pose,
// its rigid pieces attached to it. All hidden.
bool MakeCopy(Copy& c) {
    c = Copy{};
    c.body = AddComponent(g_poseableClass, true);
    if (!c.body || !Quiet(c.body)) return false;
    for (uintptr_t& part : c.parts) {
        part = AddComponent(g_poseableClass, true);
        if (!part || !Quiet(part) || !Attach(part, c.body) || !Follow(part, c.body)) return false;
    }
    for (uintptr_t& piece : c.rigid) {
        piece = AddComponent(g_staticMeshClass, true);
        if (!piece || !Quiet(piece) || !Attach(piece, c.body)) return false;
    }
    return true;
}

// The copies a side's ring is to have: ghost_delay + 1 (ghost_delay may grow while playing; a ring never shrinks).
int RingWanted() { return echo::Slots(std::clamp(settings::Current().ghostDelay, 1, echo::kMaxDelay)); }

// One more copy of the side's ring (72 game calls with 8 part slots and 4 rigid piece slots). The ring is made a copy
// a frame of its side, not all at the spawn of the host (26 copies, 1,872 calls with ghost_delay 12, in one frame):
// a frame with no echo on makes the next copy (PlaySide), and an echo's frame that writes a copy not made yet makes it
// (EchoFrame): at its k-th frame an echo writes copy k at most, so a step soon after the spawn starts its echo on time
// and no frame makes more than one copy. Said in the log once the ring has the copies ghost_delay asks.
bool GrowOne(Side& side, int s) {
    const uint64_t calls = g_calls, start = ticks::Now();
    if (side.made >= kRing) return Fail("ring", "no slot left for a copy");  // cannot be: wanted <= kRing
    if (!MakeCopy(side.ring[side.made])) return false;
    ++side.made;
    const uint64_t took = ticks::Now() - start;
    ++side.grownFrames;
    side.grownCalls += g_calls - calls;
    side.grownLongest = std::max(side.grownLongest, took);
    const int wanted = RingWanted();
    if (side.made < wanted) return true;
    if (LogIsOn())
        Log("GHOST_HOST P%d ring %s %d copies (ghost_delay %d + 1), a copy a frame: %d frame(s), %llu game calls, the "
            "longest frame's build %.1f us",
            s + 1,
            side.grownFrom ? ("grown from " + std::to_string(side.grownFrom) + " to").c_str() : "ready:", side.made,
            wanted - 1, side.grownFrames, Ull(side.grownCalls), ticks::Us(side.grownLongest));
    side.grownFrom = side.made;
    side.grownFrames = 0;
    side.grownCalls = side.grownLongest = 0;
    return true;
}

// The match's host: a plain actor at the origin with a root; each side's ring is made a copy a frame from then
// (GrowOne).
bool SpawnHost() {
    uintptr_t world = fighters::Holding(0) ? fighters::Holding(0) : fighters::Holding(1);
    if (!world) return false;  // no fighter yet: at the next frame
    if (++g.hosts > kMaxHosts) return Fail("host", "spawned too often in this match");
    const uint64_t before = g_calls;
    ue::Parms p(g_spawn.layout);
    p.Set("WorldContextObject", world, "ObjectProperty");
    p.Set("ActorClass", g_actorClass, "ClassProperty");
    p.Set("SpawnTransform", kIdentity, "StructProperty");
    p.Set("CollisionHandlingOverride", kAlwaysSpawn, "EnumProperty");
    p.Set("TransformScaleMethod", kMultiplyWithRoot, "EnumProperty");
    if (!Run(g_spawn, g_statics, p)) return false;
    uintptr_t actor = 0;
    if (!p.Get("ReturnValue", actor) || !actor) return Fail(g_spawn.Name(), "no actor");
    ue::Parms f(g_finish.layout);
    f.Set("Actor", actor, "ObjectProperty");
    f.Set("SpawnTransform", kIdentity, "StructProperty");
    f.Set("TransformScaleMethod", kMultiplyWithRoot, "EnumProperty");
    if (!Run(g_finish, g_statics, f)) return false;
    g.host = actor;
    for (Side& side : g.sides) {  // what an earlier host held went with it
        side.made = side.grownFrom = side.grownFrames = 0;
        side.grownCalls = side.grownLongest = 0;
        side.visible = -1;
        side.echo = echo::Echo{};
        side.mid = side.midParent = 0;
        side.midLook = nullptr;
    }
    if (!AddComponent(g_sceneClass, false)) return false;  // the root
    if (LogIsOn())
        Log("GHOST_HOST %s = %#llx: spawned with its root (%llu game calls); each side's ring of %d copies "
            "(ghost_delay "
            "+ 1), each a body, %zu part slots and %zu rigid piece slots, hidden, is made a copy a frame",
            ue::ObjName(actor).c_str(), Ull(actor), Ull(g_calls - before), RingWanted(), kMaxParts, kMaxRigid);
    return true;
}

// The data a material can read per component (CustomPrimitiveData; in game every slot is a MaterialInstanceDynamic,
// yet the copies sharing them showed the meshes' own colours: the colours are here). The values in use and the
// defaults, float by float. With `seen`, how many and the first ones, for the log.
bool CopyCustomData(uintptr_t copy, uintptr_t source, std::string* seen) {
    struct Kind {
        int offset;
        const Fn* fn;
        const char* name;
    };
    const Kind kinds[] = {{g_customDataInternalOffset, &g_setCustomData, "custom_data"},
                          {g_customDataOffset, &g_setDefaultCustomData, "defaults"}};
    for (const Kind& k : kinds) {
        if (k.offset <= 0 || !k.fn->func) {
            if (seen) *seen += std::string(" ") + k.name + "=?";
            continue;
        }
        const uintptr_t data = RdOr<uintptr_t>(source + k.offset, 0);  // TArray<float>: pointer, then Num
        const int32_t num = RdOr<int32_t>(source + k.offset + 8, -1);
        float values[kMaxCustomData];
        const bool readable = num > 0 && num <= kMaxCustomData && Plausible(data) &&
                              SafeCopy(values, data, static_cast<size_t>(num) * sizeof(float));
        if (seen) {
            *seen += std::string(" ") + k.name + "=" + std::to_string(num);
            for (int32_t i = 0; readable && i < num && i < 8; ++i) {
                char v[24];
                snprintf(v, sizeof v, "%s%.3g", i ? " " : " (", values[i]);
                *seen += v;
            }
            if (readable) *seen += num > 8 ? " ...)" : ")";
        }
        for (int32_t i = 0; readable && i < num; ++i) {
            ue::Parms p(k.fn->layout);
            p.Set("DataIndex", i, "IntProperty");
            p.Set("Value", values[i], "FloatProperty");
            if (!Run(*k.fn, copy, p)) return false;
        }
    }
    return true;
}

// How many material slots a mesh component has (kMaxSlots at most); false if a call failed.
bool NumMaterials(uintptr_t component, int32_t& count) {
    ue::Parms n(g_numMaterials.layout);
    if (!Run(g_numMaterials, component, n)) return false;
    count = 0;
    return (n.Get("ReturnValue", count) && count >= 0 && count <= kMaxSlots) || Fail(g_numMaterials.Name(), "no count");
}

bool SetMaterial(uintptr_t copy, int32_t slot, uintptr_t material) {
    ue::Parms set(g_setMaterial.layout);
    set.Set("ElementIndex", slot, "IntProperty");
    set.Set("Material", material, "ObjectProperty");
    return Run(g_setMaterial, copy, set);
}

// The copy gets what the source shows in each material slot, then its custom data: the customisation's colours, not
// the mesh's own. With `seen`, what was copied for the log: "3 slot(s) overrides=3 [MaterialInstanceDynamic, ...]
// custom_data=12 (...) defaults=0".
bool CopyMaterials(uintptr_t copy, uintptr_t source, std::string* seen) {
    int32_t count = 0;
    if (!NumMaterials(source, count)) return false;
    if (seen) {
        const int32_t overrides = g_overridesOffset > 0 ? RdOr<int32_t>(source + g_overridesOffset + 8, -1) : -1;
        *seen += " " + std::to_string(count) + " slot(s) overrides=" + std::to_string(overrides) + " [";
    }
    for (int32_t i = 0; i < count; ++i) {
        ue::Parms get(g_getMaterial.layout);
        get.Set("ElementIndex", i, "IntProperty");
        uintptr_t m = 0;
        if (!Run(g_getMaterial, source, get)) return false;
        get.Get("ReturnValue", m);
        if (seen)
            *seen += std::string(i ? ", " : "") + (m ? ue::ClassName(m) : "none") +
                     (i == 0 && m ? materials::InstanceInfo(m) : "");
        if (m && !SetMaterial(copy, i, m)) return false;
    }
    if (seen) *seen += "]";
    return CopyCustomData(copy, source, seen);
}

// Every slot of the copy's piece takes the same material (the copy's ghost material).
bool SetAllMaterials(uintptr_t copy, uintptr_t material) {
    int32_t count = 0;
    if (!NumMaterials(copy, count)) return false;
    for (int32_t i = 0; i < count; ++i)
        if (!SetMaterial(copy, i, material)) return false;
    return true;
}

bool SetScalar(uintptr_t mid, const ue::FName& name, float value) {
    ue::Parms p(g_setScalar.layout);
    p.Set("ParameterName", name, "NameProperty");
    p.Set("Value", value, "FloatProperty");
    return Run(g_setScalar, mid, p);
}

bool SetVector(uintptr_t mid, const ue::FName& name, const LinearColor& value) {
    ue::Parms p(g_setVector.layout);
    p.Set("ParameterName", name, "NameProperty");
    p.Set("Value", value, "StructProperty");
    return Run(g_setVector, mid, p);
}

// A MaterialInstanceDynamic on `parent`, kept by the host (its outer).
uintptr_t CreateMid(uintptr_t parent) {
    ue::Parms p(g_createMid.layout);
    p.Set("WorldContextObject", g.host, "ObjectProperty");
    p.Set("Parent", parent, "ObjectProperty");
    p.Set("OptionalName", kNoName, "NameProperty");
    p.Set("CreationFlags", uint8_t{0}, "EnumProperty");
    if (!Run(g_createMid, g_materialStatics, p)) return 0;
    uintptr_t mid = 0;
    if (!p.Get("ReturnValue", mid) || !mid)
        Fail(g_createMid.Name(), "no material instance");
    else if (mid == parent || ue::ClassName(mid) != "MaterialInstanceDynamic")
        // Every parameter Zanzo sets goes on this MID only: never on the shared material the fighters draw.
        Fail(g_createMid.Name(), ("gave " + ue::ObjName(mid) + " (" + ue::ClassName(mid) +
                                  "), not a new MaterialInstanceDynamic: no parameter is set on it"));
    return g.off ? 0 : mid;
}

// The parent of the copies' ghost material as ghost_material asks (0: ghost_base, found by its name; N: the material
// numbered N; -1 or not loaded: none, the copies keep the fighter's own materials), said in the log when the choice
// changes (GHOST_LOOK).
uintptr_t GhostParent(Side& side, int s, const GhostLook& look) {
    const settings::Settings& st = *look.settings;
    const int pick = st.ghostMaterial;
    uintptr_t material = 0;
    std::string name;
    int number = pick;
    bool known = false;
    if (pick == 0) {
        name = look.base ? look.baseName : st.ghostBase;
        material = look.base;
        number = look.baseNumber;
        known = material != 0;
    } else if (pick > 0) {
        known = materials::Candidate(pick, material, name);
    }
    const bool live = known && ue::IsLiveObject(material);
    if (!LogIsOn()) return live ? material : 0;  // the choice is said when it changes, if there is a log to say it in
    const std::string key =
        std::to_string(pick) + (pick == 0 ? "|" + st.ghostBase + "|" + look.baseName : "") + (live ? "" : "|-");
    if (key != side.lookLogged) {
        side.lookLogged = key;
        if (pick < 0)
            Log("GHOST_LOOK P%d the fighter's own materials", s + 1);
        else if (live)
            Log("GHOST_LOOK P%d ghost on %s (#%d, 0 = not numbered): colour %zu, opacity %zu, other %zu parameter(s) "
                "found",
                s + 1, name.c_str(), number, look.colors.size(), look.opacities.size(), look.scalars.size());
        else
            Log("GHOST_LOOK P%d %s: the fighter's own materials instead", s + 1,
                known ? (name + " is no longer loaded").c_str()
                      : (pick == 0 ? "no ghost_base of '" + name + "' is loaded (no fighter of this match has it?)"
                                   : "this number is not in this session's MAT_ lines")
                            .c_str());
    }
    return live ? material : 0;
}

// The mist's image `texture` in each texture parameter of the look (a texture no longer there is not given).
bool SetTextures(uintptr_t mid, const GhostLook& look, uintptr_t texture) {
    if (!g_setTexture.func || !ue::IsLiveObject(texture)) return true;
    for (const auto& [text, n] : look.textures) {
        ue::Parms p(g_setTexture.layout);
        p.Set("ParameterName", n, "NameProperty");
        p.Set("Value", texture, "ObjectProperty");
        if (!Run(g_setTexture, mid, p)) return false;
    }
    return true;
}

// What the mist put on a side's ghost, once per side, base and choice in the session (GHOST_TEXTURE_SET).
void LogTextures(const Side& side, int s, const GhostLook& look, const std::vector<assets::Texture>& images) {
    static std::set<std::string> logged;  // game thread only
    if (!LogIsOn()) return;
    const std::string base = ue::ObjName(side.midParent);
    std::string params, files;
    for (const auto& [text, n] : look.textures) params += (params.empty() ? "" : ",") + text;
    for (const assets::Texture& t : images) files += (files.empty() ? "" : ",") + t.file;
    if (!logged
             .insert(std::to_string(s) + "|" + base + "|" + params + "|" + files + "|" +
                     look.settings->ghostTextureParams)
             .second)
        return;
    std::string line = "P" + std::to_string(s + 1) + " " + base + " (its own " + ue::ObjName(side.mid) + "): ";
    if (!g_setTexture.func) {
        line += "no image put: SetTextureParameterValue is not there (GHOSTS_INIT)";
    } else if (look.textures.empty()) {
        line += "no texture parameter to put " + images[0].file + " in (ghost_texture_params '" +
                look.settings->ghostTextureParams +
                "': with *, the base and its parents bind none; name the base's own in ghost_texture_params)";
    } else {
        const assets::Texture& first = images[side.flipShown < images.size() ? side.flipShown : 0];
        for (size_t i = 0; i < look.textures.size(); ++i)
            line += (i ? ", " : "") + look.textures[i].first + "=" + first.name + " (" + first.file + ")";
        if (images.size() > 1)
            line += " | a flipbook of " + std::to_string(images.size()) + " images, " +
                    std::to_string(look.settings->ghostTextureFrameTicks) + " frame(s) each";
        if (!look.scrolls.empty()) line += " | " + std::to_string(look.scrolls.size()) + " scalar(s) scrolled";
    }
    LogLong("GHOST_TEXTURE_SET ", line);
}

// The ghost's colour and the other parameters the settings name, on the side's material; its opacity, `opacity`; the
// mist's image (the flipbook's of the side's frame now) in its texture parameters.
bool Paint(Side& side, int s, const GhostLook& look, float opacity) {
    const uintptr_t mid = side.mid;
    const settings::Settings& st = *look.settings;
    const LinearColor colour{st.ghostRed, st.ghostGreen, st.ghostBlue, 1.0F};
    for (const ue::FName& n : look.colors)
        if (!SetVector(mid, n, colour)) return false;
    for (const auto& [n, value] : look.scalars)
        if (!SetScalar(mid, n, value)) return false;
    for (const ue::FName& n : look.opacities)
        if (!SetScalar(mid, n, opacity)) return false;
    side.flipShown = SIZE_MAX;
    side.scrolledAt = UINT64_MAX;
    const std::vector<assets::Texture>& images = assets::Textures();
    if (images.empty()) return true;
    const size_t frame = mist::FlipFrame(side.ticks, st.ghostTextureFrameTicks, images.size());
    if (!SetTextures(mid, look, images[frame].object)) return false;
    side.flipShown = frame;
    LogTextures(side, s, look, images);
    return true;
}

// The mist flowing while the side's ghost is seen: the flipbook's next image when its time comes, the scrolled scalars
// moved at each new frame of the side (texture widths a frame, wrapped into 0 to 1).
bool Flow(Side& side) {
    if (!side.ghost || !side.echo.Visible() || !side.midLook) return true;
    const GhostLook& look = *side.midLook;
    const std::vector<assets::Texture>& images = assets::Textures();
    if (images.size() > 1 && !look.textures.empty()) {
        const size_t frame = mist::FlipFrame(side.ticks, look.settings->ghostTextureFrameTicks, images.size());
        if (frame != side.flipShown) {
            if (!SetTextures(side.mid, look, images[frame].object)) return false;
            side.flipShown = frame;
        }
    }
    if (!look.scrolls.empty() && side.ticks != side.scrolledAt) {
        for (const auto& [n, speed] : look.scrolls)
            if (!SetScalar(side.mid, n, mist::Scroll(side.ticks, speed))) return false;
        side.scrolledAt = side.ticks;
    }
    return true;
}

// A copy made ready for the side's echo, at its first write in it: the fighter's meshes as they were at its start, and
// the side's ghost material on every slot (or the fighter's own materials, as they are now).
bool Prepare(Side& side, int s, Copy& c) {
    const fighters::Look& look = side.look;
    bool changed = false;
    if (c.bodyAsset != look.bodyAsset) {
        if (!SetAsset(c.body, look.bodyAsset)) return false;
        c.bodyAsset = look.bodyAsset;
        changed = true;
    }
    for (size_t i = 0; i < kMaxParts; ++i) {
        const uintptr_t want = i < look.parts.size() ? look.parts[i].asset : 0;
        if (c.partAssets[i] == want) continue;
        if (!SetAsset(c.parts[i], want)) return false;
        c.partAssets[i] = want;
        changed = true;
    }
    if (changed)
        for (size_t i = 0; i < kMaxParts; ++i)
            if (c.partAssets[i] && !Follow(c.parts[i], c.body)) return false;
    for (size_t i = 0; i < kMaxRigid; ++i) {
        const uintptr_t want = i < look.rigid.size() ? look.rigid[i].asset : 0;
        if (c.rigidAssets[i] == want) continue;
        if (!Run1(g_setStaticMesh, c.rigid[i], "NewMesh", want)) return false;
        c.rigidAssets[i] = want;
        changed = true;
    }
    if (side.ghost) {  // J2: the side's ghost material on every slot
        if (c.applied != side.mid || changed) {
            if (!SetAllMaterials(c.body, side.mid)) return false;
            for (size_t i = 0; i < kMaxParts && i < look.parts.size(); ++i)
                if (!SetAllMaterials(c.parts[i], side.mid)) return false;
            for (size_t i = 0; i < kMaxRigid && i < look.rigid.size(); ++i)
                if (!SetAllMaterials(c.rigid[i], side.mid)) return false;
            c.applied = side.mid;
        }
    } else {
        c.applied = 0;
        // The fighter's materials at every echo: the game may set them after the match starts. The first copy of a
        // side in a match writes what it copied (GHOST_MATERIALS).
        std::string seen;
        std::string* log = side.materialsLogged || !LogIsOn() ? nullptr : &seen;
        if (log) seen = "body";
        if (!CopyMaterials(c.body, look.body, log)) return false;
        for (size_t i = 0; i < kMaxParts && i < look.parts.size(); ++i) {
            if (log) seen += "; " + ue::ObjName(look.parts[i].component);
            if (!ue::IsLiveObject(look.parts[i].component)) continue;
            if (!CopyMaterials(c.parts[i], look.parts[i].component, log)) return false;
        }
        for (size_t i = 0; i < kMaxRigid && i < look.rigid.size(); ++i) {
            if (log) seen += "; " + ue::ObjName(look.rigid[i].component);
            if (!ue::IsLiveObject(look.rigid[i].component)) continue;
            if (!CopyMaterials(c.rigid[i], look.rigid[i].component, log)) return false;
        }
        if (log) {
            side.materialsLogged = true;
            LogLong(("GHOST_MATERIALS P" + std::to_string(s + 1) + " ").c_str(), seen);
        }
    }
    c.ready = side.echoes;
    return true;
}

// "410.3 us".
std::string Us(uint64_t t) {
    char b[24];
    snprintf(b, sizeof b, "%.1f us", ticks::Us(t));
    return b;
}

// What an echo did, when it ends (GHOST_ECHO): the candidates for the step's end, and the game calls it made. How its
// poses went while seen goes into the match's count.
void LogEcho(const Side& side, int s, const char* why) {
    const echo::Rules& r = side.echo.RulesInForce();
    const echo::Cadence& seen = side.echo.Seen();
    g_fresh += static_cast<uint64_t>(seen.fresh);
    g_waiting += static_cast<uint64_t>(seen.waiting);
    if (!LogIsOn()) return;  // no text made for no log
    const size_t parts = side.look.parts.size() < kMaxParts ? side.look.parts.size() : kMaxParts;
    const size_t rigid = side.look.rigid.size() < kMaxRigid ? side.look.rigid.size() : kMaxRigid;
    LogLong(
        ("GHOST_ECHO P" + std::to_string(s + 1) + " ").c_str(),
        std::string(why) + ": " + side.echo.Describe() + " | " + std::to_string(echo::Slots(r.delay)) +
            " copies of a body, " + std::to_string(parts) + " part(s), " + std::to_string(rigid) + " rigid piece(s)" +
            (side.look.parts.size() > kMaxParts || side.look.rigid.size() > kMaxRigid ? " (more than the slots)" : "") +
            (side.ghost ? ", ghost material" : ", the fighter's materials") +
            " | game calls: " + std::to_string(side.startCalls) + " at the start (" + Us(side.startTicks) +
            "), at most " + std::to_string(side.readyCalls) +
            " in a frame while the copies get ready (the longest frame " + Us(side.readyTicks) + "), at most " +
            std::to_string(side.maxCalls) + " in a frame after (the longest " + Us(side.maxTicks) + ")");
}

// An evade of the other side's attack shows side `s`'s echo, hidden until then (GHOST_SHOW): at the anticipated EVADE,
// or at the verdict's when that did not show it; Sync puts it on screen. `on` says it for the log.
void Show(Side& side, int s, const evade::Cue& c, const char* on) {
    echo::Echo& e = side.echo;
    if (!e.On()) {
        const settings::Settings& st = settings::Current();
        if (st.evade && LogIsOn())
            Log("GHOST_SHOW P%d none on %s: %s", s + 1, on,
                settings::EvadeSide(st, s) ? "no echo of its step" : ("not in evade_sides " + st.evadeSides).c_str());
        return;
    }
    if (!e.RulesInForce().hidden) return;  // shown from its first frame (evade = 0)
    const bool first = e.ShownFrom() < 0, fading = e.Cancelling();
    if (!e.Reveal()) {  // shown by another evade: it holds it too
        Log("GHOST_SHOW P%d already shown on %s (from frame %d of its step)", s + 1, on, e.RevealedAt());
        return;
    }
    if (first) ++g_shown;
    ++g_cued[static_cast<int>(c.kind)];
    if (fading)
        Log("GHOST_SHOW P%d on %s: whole again at frame %d of its step, it was fading out (seen since frame %d)", s + 1,
            on, e.Age(), e.RevealedAt());
    else
        Log("GHOST_SHOW P%d on %s: seen from frame %d of its step for %d frames, %s", s + 1, on, e.RevealedAt(),
            e.RulesInForce().life, e.Frozen() ? "where it froze (the fighter stopped)" : "following the fighter");
}

// An evade that showed side `s`'s echo does not stand (the attack touched, the verdict refused it, the attack ended
// before its first active frame, a rollback undid it): the echo fades out, unless another evade shows it too
// (GHOST_CANCEL). `on` says it for the log.
void Cancel(Side& side, int s, const evade::Cue& c, const char* on) {
    echo::Echo& e = side.echo;
    if (!e.On() || !e.RulesInForce().hidden) return;
    const bool shown = e.Visible();
    if (e.Withdraw()) {
        ++g_cued[static_cast<int>(c.kind)];
        Log("GHOST_CANCEL P%d on %s: fading out over %d frames from frame %d of its step%s", s + 1, on,
            e.RulesInForce().cancel, e.Age(),
            c.kind == evade::Cue::Kind::Withdrawn ? " (shown again if the replay evades)" : "");
    } else if (shown) {
        Log("GHOST_CANCEL P%d left shown on %s: another evade shows it too", s + 1, on);
    }
}

// What the evade rule did to side `s`'s afterimage at this pass (the cues of the other side's attacks, in their order),
// for its echo hidden until an evade (evade = 1). An echo shown from its first frame (evade = 0) is left as it is.
void Judged(Side& side, int s, const verdicts::Defender& rule) {
    for (const evade::Cue& c : rule.cues) {
        const std::string on = LogIsOn() ? evade::Describe(c, kSide[1 - s], kSide[s]) : std::string();
        if (c.Shows())
            Show(side, s, c, on.c_str());
        else
            Cancel(side, s, c, on.c_str());
    }
}

// The copy the game shows for the side, hidden (-1: none).
bool Hide(Side& side) {
    const int shown = std::exchange(side.visible, -1);
    return shown < 0 || SetVisible(side.ring[shown].body, false);
}

// The ghost's opacity made the echo's: as painted at its start for the first half of its life, then down to 0 when its
// time is up (ghost_fade), and down to 0 over the frames of a fade-out after a Withdraw; set when it changes (once a
// frame at most while it fades, never while it is whole), so a reveal during a fade-out has it whole again at once.
bool Light(Side& side) {
    const echo::Echo& e = side.echo;
    if (!side.ghost || !e.Visible()) return true;
    const float want = side.opacity * (settings::Current().ghostFade ? e.Fade() : 1.0F) * e.Fading();
    if (want == side.lit) return true;
    for (const ue::FName& n : side.midLook->opacities)  // the names its MID was painted with
        if (!SetScalar(side.mid, n, want)) return false;
    side.lit = want;
    return true;
}

// The copy the game shows for the side made the one its echo shows now (none: hidden, or over), and its opacity, once a
// pass's calls are made: one copy hidden and one shown at most, so the pose on screen changes once a frame. The copy
// shown is put where its fighter was when it took its pose, the body first (the rigid pieces hang from it).
bool Sync(Side& side) {
    const int want = side.echo.Showing();
    if (want != side.visible) {
        if (!Hide(side)) return false;
        if (want < 0) return true;
        Copy& c = side.ring[want];
        if (!c.placed) {
            if (!PlaceAt(c.body, c.at)) return false;
            for (size_t i = 0; i < kMaxRigid; ++i)
                if (c.rigidKnown[i] && !PlaceAt(c.rigid[i], c.rigidAt[i])) return false;
            c.placed = true;
        }
        if (!SetVisible(c.body, true)) return false;
        side.visible = want;
    }
    return Light(side) && Flow(side);
}

// A step begins on a side with no echo: one starts from its fighter as it is now (if its meshes are known yet), hidden
// until an evade (evade = 1) or shown at once.
bool StartEcho(int s) {
    Side& side = g.sides[s];
    fighters::Look look;
    if (!fighters::LookOf(s, look) || look.actor != fighters::Holding(s) || !look.body || !look.bodyAsset ||
        !ue::IsLiveObject(look.body))
        return true;  // the fighter's meshes not known yet (the scan follows the start of the match)
    const settings::Settings& st = settings::Current();
    echo::Rules rules;
    rules.delay = std::clamp(st.ghostDelay, 1, echo::kMaxDelay);
    rules.life = st.ghostFrames > 0 ? st.ghostFrames : 1;
    rules.hidden = st.evade;
    const GhostLook& paint = *g_look.load(std::memory_order_acquire);
    side.ghost = false;
    if (const uintptr_t parent = GhostParent(side, s, paint)) {
        if (side.midParent != parent || side.midLook != &paint || !ue::IsLiveObject(side.mid)) {
            side.mid = CreateMid(parent);
            if (!side.mid) return false;
            side.midParent = parent;
            side.midLook = &paint;
        }
        if (!Paint(side, s, paint, st.ghostOpacity)) return false;
        side.opacity = side.lit = st.ghostOpacity;
        side.ghost = true;
    }
    side.look = std::move(look);
    ++side.echoes;
    side.startCalls = side.readyCalls = side.maxCalls = 0;
    side.startTicks = side.readyTicks = side.maxTicks = 0;
    side.echo.Start(rules);
    ++g_echoes;
    if (!rules.hidden) ++g_shown;
    return true;
}

// A frame of the side's echo: the fighter as it is now copied into the copy the ring writes (its pose; its place and
// its rigid pieces' kept for when it is shown), the copy shown until now hidden first (it is that one); nothing while
// it is frozen (the fighter stands still). Sync then shows the copy of `delay` frames ago, faded as it is then.
// `awaited`: an evade may still show it.
bool EchoFrame(int s, uint32_t move, bool on, bool awaited) {
    Side& side = g.sides[s];
    const fighters::Look& look = side.look;
    if (!on) {
        EndEcho(side, s, "the copies are off");
        return true;
    }
    if (look.actor != fighters::Holding(s) || !ue::IsLiveObject(look.body)) {
        EndEcho(side, s, "the fighter left");
        return true;
    }
    Transform where{};
    if (!WorldOf(look.body, where)) return false;
    const echo::Step step = side.echo.Feed(
        {.x = where.translation[0], .y = where.translation[1], .z = where.translation[2], .move = move}, awaited);
    if (step.over) {
        LogEcho(side, s,
                step.dropped ? "no evade (hidden, its step over, no attack on it left to judge)" : "its time is up");
        return true;
    }
    if (step.write >= 0) {
        // The copy this frame writes, made now if the ring is not whole yet (GrowOne: one copy in a frame at most).
        if (side.made <= step.write && !GrowOne(side, s)) return false;
        Copy& c = side.ring[step.write];
        if (side.visible == step.write && !Hide(side)) return false;
        if (c.ready != side.echoes && !Prepare(side, s, c)) return false;
        // The pose now, and where it is: the body where the MasterMesh is, each rigid piece where its original is
        // (they hang from sockets of the fighter, not from the copy's bones).
        if (!Run1(g_copyPose, c.body, "InComponentToCopy", look.body)) return false;
        c.at = where;
        for (size_t i = 0; i < kMaxRigid; ++i) {
            c.rigidKnown[i] = i < look.rigid.size() && ue::IsLiveObject(look.rigid[i].component);
            if (c.rigidKnown[i] && !WorldOf(look.rigid[i].component, c.rigidAt[i])) return false;
        }
        c.placed = false;
    }
    return true;
}

}  // namespace

void ResolveLook(std::string& report) {
    std::lock_guard<std::mutex> lock(g_lookMu);
    const settings::Settings& st = settings::Current();
    auto look = std::make_unique<GhostLook>();
    look->settings = &st;
    std::string found, missing;
    auto name = [&](const std::string& text, ue::FName& out) {
        const bool ok = ue::FindName(text.c_str(), out);
        (ok ? found : missing) += " '" + text + "'";
        return ok;
    };
    for (const std::string& n : settings::Names(st.ghostColorParams))
        if (ue::FName f; name(n, f)) look->colors.push_back(f);
    for (const std::string& n : settings::Names(st.ghostOpacityParams))
        if (ue::FName f; name(n, f)) look->opacities.push_back(f);
    std::vector<std::pair<std::string, float>> scalars;
    std::string unused;
    settings::NamedValues(st.ghostScalars, scalars, unused);  // checked when the ini was read
    for (const auto& [n, value] : scalars)
        if (ue::FName f; name(n, f)) look->scalars.emplace_back(f, value);
    if (!settings::NamedValues(st.ghostTextureScroll, scalars, unused)) scalars.clear();
    for (const auto& [n, speed] : scalars)
        if (ue::FName f; name(n, f)) look->scrolls.emplace_back(f, speed);
    std::string bases;
    for (const std::string& n : settings::Names(st.ghostBase)) {
        int number = 0;
        const uintptr_t m = materials::Find(n, number);
        bases += " '" + n + "' " + (m ? "loaded (#" + std::to_string(number) + ")" : "NOT loaded");
        if (m && !look->base) {
            look->base = m;
            look->baseName = n;
            look->baseNumber = number;
        }
    }
    // The mist's texture parameters (M2): with *, every one the parent the ghost is built on and its parents bind (the
    // base ghost_base chose, or the material numbered ghost_material); then the ones named, if the name pool has them.
    const std::vector<std::string> wanted = settings::Names(st.ghostTextureParams);
    uintptr_t parent = st.ghostMaterial == 0 ? look->base : 0;
    if (std::string unusedName; st.ghostMaterial > 0) materials::Candidate(st.ghostMaterial, parent, unusedName);
    auto addTexture = [&look](const std::string& text, const ue::FName& f) {
        for (const auto& [t, n] : look->textures)
            if (t == text) return;
        look->textures.emplace_back(text, f);
    };
    if (mist::AllParams(wanted) && parent)
        for (const auto& [text, f] : materials::TextureParams(parent)) addTexture(text, f);
    for (const std::string& n : wanted)
        if (n != "*" && !mist::AllParams({n}))
            if (ue::FName f; name(n, f)) addTexture(n, f);
    std::string textures;
    for (const auto& [t, n] : look->textures) textures += (textures.empty() ? "" : ", ") + t;
    // The base chosen, for the black mist (M0): its path (what ghost_base_path takes) and the parameters of each
    // instance down to its base material, with the textures they bind.
    look->report = "ghost_base" + (bases.empty() ? std::string(" none") : bases) +
                   (look->base ? " -> " + look->baseName : std::string(" -> none loaded")) + ", ghost_material " +
                   std::to_string(st.ghostMaterial) + " | parameters found:" + (found.empty() ? " none" : found) +
                   (missing.empty() ? "" : " | NOT in the name pool (no material loaded has them):" + missing) +
                   " | ghost_texture_params '" + st.ghostTextureParams + "' -> " +
                   (textures.empty() ? std::string("none (the mist is put nowhere)") : "[" + textures + "]") +
                   (look->base ? " | base " + materials::Details(look->base) : "");
    report = look->report;
    g_look.store(look.get(), std::memory_order_release);
    g_looks.push_back(std::move(look));
}

bool Init(std::string& report) {
    std::vector<std::string> paths = {"/Script/Engine.Default__GameplayStatics",
                                      "/Script/Engine.Actor",
                                      "/Script/Engine.SceneComponent",
                                      "/Script/Engine.PoseableMeshComponent",
                                      "/Script/Engine.MeshComponent",
                                      "/Script/Engine.PrimitiveComponent",
                                      "/Script/Engine.StaticMeshComponent",
                                      "/Script/Engine.Default__KismetMaterialLibrary"};
    constexpr size_t kFirstFn = 8;  // the functions follow the classes in `paths`
    for (const Fn* fn : kFns) paths.emplace_back(fn->path);
    const std::vector<uintptr_t> found = ue::FindObjects(paths);
    std::string missing, skipped;
    for (size_t i = 0; i < paths.size(); ++i)
        if (!found[i]) (i >= kFirstFn && kFns[i - kFirstFn]->optional ? skipped : missing) += " " + paths[i];
    if (!missing.empty()) {
        report = "missing:" + missing;
        return false;
    }
    g_statics = found[0];
    g_actorClass = found[1];
    g_sceneClass = found[2];
    g_poseableClass = found[3];
    g_staticMeshClass = found[6];
    g_overridesOffset = ue::ParamOffset(found[4], "OverrideMaterials");  // only for the log
    g_customDataOffset = ue::ParamOffset(found[5], "CustomPrimitiveData");
    g_customDataInternalOffset = ue::ParamOffset(found[5], "CustomPrimitiveDataInternal");
    g_materialStatics = found[7];
    std::string unfit;  // a function whose parameters do not fit in its buffer (ue::Layout) is never called
    for (size_t i = 0; i < std::size(kFns); ++i) {
        kFns[i]->func = found[kFirstFn + i];
        kFns[i]->layout = ue::Layout::For(found[kFirstFn + i]);
        if (kFns[i]->func && !kFns[i]->layout.Ok())
            unfit += std::string(" ") + kFns[i]->Name() + " (" + kFns[i]->layout.Error() + ")";
    }
    if (!unfit.empty()) {
        report = "parameters not as reflection should give them:" + unfit;
        return false;
    }
    // The mist's call: left out (the ghost keeps the base's textures) if its parameters are not the expected ones.
    if (g_setTexture.func) {
        const ue::Param* n = g_setTexture.layout.Find("ParameterName");
        const ue::Param* v = g_setTexture.layout.Find("Value");
        if (!n || n->type != "NameProperty" || !v || v->type != "ObjectProperty") {
            g_setTexture.func = 0;
            skipped += " SetTextureParameterValue (its parameters are not ParameterName, Value)";
        }
    }
    char b[256];
    snprintf(b, sizeof b,
             "%zu functions, an echo per side on a ring of ghost_delay + 1 copies (%d at most) | override materials "
             "%#x, custom data in use %#x, defaults %#x%s%s",
             std::size(kFns), kRing, g_overridesOffset, g_customDataInternalOffset, g_customDataOffset,
             skipped.empty() ? "" : " | without (optional):", skipped.c_str());
    report = b;
    std::string params;
    ResolveLook(params);  // before g_ready: the game thread always finds a look
    report += " | " + params;
    g_ready.store(true, std::memory_order_release);
    return true;
}

void NewMatch() {
    g_match.fetch_add(1);
    g_running = true;
}

std::string MatchLeft() {
    g_running = false;
    uint64_t cued[evade::kCueKinds];
    for (int i = 0; i < evade::kCueKinds; ++i) cued[i] = g_cued[i].exchange(0);
    using Kind = evade::Cue::Kind;
    const auto n = [&cued](Kind k) { return Ull(cued[static_cast<int>(k)]); };
    char b[320];
    snprintf(b, sizeof b,
             "echoes=%llu shown=%llu failures=%llu | reveals: %llu ahead, %llu at the verdict; faded out: %llu "
             "refused, %llu ended, %llu withdrawn | poses while seen: %llu new, %llu waiting",
             Ull(g_echoes.exchange(0)), Ull(g_shown.exchange(0)), Ull(g_failures.exchange(0)), n(Kind::Ahead),
             n(Kind::Verdict), n(Kind::Refused), n(Kind::Ended), n(Kind::Withdrawn), Ull(g_fresh.exchange(0)),
             Ull(g_waiting.exchange(0)));
    return b;
}

namespace {

// The echoes after a pass: the most seen of the two sides'.
Load Held() {
    Load most = Load::None;
    for (const Side& side : g.sides) {
        const echo::Echo& e = side.echo;
        if (e.On()) most = std::max(most, !e.Visible() ? Load::Hidden : e.Cancelling() ? Load::Fading : Load::Shown);
    }
    return most;
}

// A pass for side s: its step may start its echo (with a new frame), then what the rule said of it as the defender (at
// any pass: the verdicts come at the pair's; after the echo's start, so that an evade decided at the step's first frame
// shows it), then its echo plays the frame, then the copy shown made its echo's. False if a game call failed.
bool PlaySide(int s, const std::optional<state::Fighter>& f, bool stepStarts, const verdicts::Defender& rule) {
    Side& side = g.sides[s];
    const settings::Settings& st = settings::Current();
    const bool on = st.ghosts;
    const uint64_t before = g_calls, start = f ? ticks::Now() : 0;  // the echo's frame: its calls and time
    if (f) ++side.ticks;                                            // the mist's clock
    if (on && f && stepStarts) {
        if (side.echo.On())
            side.echo.Stepped();  // the echo goes on and follows this step too, fading
        else if ((!st.evade || settings::EvadeSide(st, s)) && !StartEcho(s))
            return false;
    }
    if (on) Judged(side, s, rule);
    if (!f) return Sync(side);  // no new frame of this side
    if (!side.echo.On()) {      // no echo this frame: the ring's next copy if it is not whole yet (GrowOne)
        if (on && side.made < RingWanted() && !GrowOne(side, s)) return false;
        return Sync(side);
    }
    // An evade may still show a hidden echo while its step goes on, or while an attack on the side whose active window
    // began during it is not judged yet (in Practice, 7 of 75 evades came as the defender left its step).
    const bool awaited = side.steps.Since().has_value() || rule.pending;
    if (!EchoFrame(s, f->move, on, awaited) || !Sync(side)) return false;
    const uint64_t calls = g_calls - before, took = ticks::Now() - start;
    const bool ready = side.echo.Followed() <= side.echo.RulesInForce().delay;
    uint64_t& most = ready ? side.readyCalls : side.maxCalls;
    uint64_t& longest = ready ? side.readyTicks : side.maxTicks;
    if (side.echo.Age() == 0) {
        side.startCalls = calls;
        side.startTicks = took;
    } else {
        most = std::max(most, calls);
        longest = std::max(longest, took);
    }
    return true;
}

// OnFrame's work, what the echoes are after it left to Held.
void Play(const state::Sides& now, const verdicts::Defenders& rule, bool callsAllowed) {
    if (!g_ready.load(std::memory_order_acquire)) return;
    // Running first, then the match: NewMatch counts the match, then sets running (both seq_cst), so a pass that sees
    // it running sees the match it runs for, never the last one's state with a new running flag (two hosts).
    const bool running = g_running.load();
    const uint32_t match = g_match.load();
    if (match != g.match) {  // a new match: the last host went with its level
        g = State{};
        g.match = match;
    }
    // The steps that begin at this frame. Every frame of a side is watched, also while no echo can start (copies off,
    // safe mode, ghosts = 0), so that a step already going on then is not taken for a new one. A frame counter that
    // goes back (a rollback, or the counter starting again at 1, also seen in Practice) is watched as it comes: a step
    // still going on then is not a new one either.
    bool stepStarts[2] = {};
    for (int s = 0; s < 2; ++s)
        if (const std::optional<state::Fighter>& f = now[s])
            stepStarts[s] = g.sides[s].steps.Feed(evade::StepOf(f->complexState), f->frame);
    // ghost_base_path and ghost_texture: loaded at the match's first pass where calls are allowed (the first frame,
    // unless the build waits for its player data check), before any echo starts; a base loaded now is in the look the
    // first ghost wears (resolved again here: the watch thread could resolve it only some frames later).
    if (running && callsAllowed &&
        assets::Pass(match, fighters::Holding(0) ? fighters::Holding(0) : fighters::Holding(1))) {
        std::string report;
        const uint64_t start = ticks::Now();
        ResolveLook(report);
        char took[64];
        snprintf(took, sizeof took, " (after GHOST_LOADED, on the game thread in %.1f ms)",
                 ticks::Us(ticks::Now() - start) / 1000);
        LogLong("GHOST_PARAMS ", report + took);
    }
    if (!running || g.off || !callsAllowed) return;
    if (!g.host || !ue::IsLiveObject(g.host)) {
        if (!settings::Current().ghosts) return;
        g.host = 0;
        if (!SpawnHost()) return;
    }
    for (int s = 0; s < 2; ++s)
        if (!PlaySide(s, now[s], stepStarts[s], rule[s])) return;
}

}  // namespace

Load OnFrame(const state::Sides& now, const verdicts::Defenders& rule, bool callsAllowed) {
    Play(now, rule, callsAllowed);
    return Held();
}

bool AnyOn() {
    for (const Side& side : g.sides)
        if (side.echo.On() || side.visible >= 0) return true;
    return false;
}

void SwitchOff(bool callsAllowed) {
    // Calls only where Play would make them: in its match, the host there, calls allowed. Otherwise there is nothing to
    // hide (the host went with its level; nothing is shown in safe mode or once the copies are off).
    const bool calls = g_ready.load(std::memory_order_acquire) && g_running.load() && g.match == g_match.load() &&
                       !g.off && callsAllowed && ue::IsLiveObject(g.host);
    for (int s = 0; s < 2; ++s) {
        Side& side = g.sides[s];
        EndEcho(side, s, "the mod is switched off (enabled = 0)");
        if (!calls)
            side.visible = -1;
        else if (!Hide(side))
            return;  // the copies are off: Fail ended both echoes and hid what it could
    }
}

}  // namespace zanzo::ghosts
