#include "ghosts.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include "fighters.h"
#include "log.h"
#include "mem.h"
#include "settings.h"
#include "ue.h"

namespace zanzo::ghosts {

namespace {

// FTransform of UE 5 (doubles, vectorized as the 96 bytes of the parameters say): rotation quaternion, translation,
// scale, 4 doubles each.
struct alignas(16) Transform {
    double rotation[4], translation[4], scale[4];
};
static_assert(sizeof(Transform) == 96);
constexpr Transform kIdentity{{0, 0, 0, 1}, {0, 0, 0, 0}, {1, 1, 1, 0}};

constexpr uint8_t kAlwaysSpawn = 1;       // ESpawnActorCollisionHandlingMethod::AlwaysSpawn
constexpr uint8_t kMultiplyWithRoot = 1;  // ESpawnActorScaleMethod::MultiplyWithRoot, the functions' default
constexpr uint8_t kNoCollision = 0;       // ECollisionEnabled::NoCollision
constexpr uint8_t kSnapToTarget = 2;      // EAttachmentRule::SnapToTarget
constexpr uint64_t kNoSocket = 0;         // FName NAME_None
constexpr int kPerSide = 3;               // copies per side, used in turn
constexpr size_t kMaxParts = 8;           // costume parts per copy (seen in game: 4 to 5 follow the body)
constexpr uint32_t kTapGap = 10;          // frames between two copies of one side
constexpr int kMaxHosts = 3;              // hosts spawned in one match before giving up

// A game function: found once by the watch thread with its empty parameters, which the game thread copies per call.
struct Fn {
    const char* path;
    uintptr_t func = 0;
    ue::Parms proto{{}, 0};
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
Fn* const kFns[] = {&g_spawn,      &g_finish,    &g_addComponent, &g_copyPose,    &g_setAsset,
                    &g_setLeader,  &g_getWorld,  &g_setWorld,     &g_attach,      &g_setVisibility,
                    &g_castShadow, &g_collision, &g_numMaterials, &g_getMaterial, &g_setMaterial};

// Written by Init before g_ready; read by the game thread after it.
uintptr_t g_statics, g_actorClass, g_sceneClass, g_poseableClass;
int g_overridesOffset = -1,
    g_customDataOffset = -1;       // MeshComponent.OverrideMaterials, PrimitiveComponent.CustomPrimitiveData
constexpr int32_t kMaxSlots = 64;  // material slots of one mesh: more is not plausible
std::atomic<bool> g_ready{false};
std::atomic<uint32_t> g_match{0};    // +1 at each match start
std::atomic<bool> g_running{false};  // from a match start to leaving the match
std::atomic<uint64_t> g_shown{0}, g_failures{0};

// ---- game thread only -------------------------------------------------------------------------------------------
struct Copy {
    uintptr_t body = 0, parts[kMaxParts] = {};
    uintptr_t bodyAsset = 0, partAssets[kMaxParts] = {};
    uint32_t hideAt = 0;  // the side's frame count at which it is hidden; 0: hidden
};
struct Side {
    Copy copies[kPerSide];
    int next = 0;
    uint32_t lastFrame = 0, frames = 0, nextTap = 0;
    bool materialsLogged = false;  // GHOST_MATERIALS written for this side in this match
};
struct State {
    uint32_t match = 0;
    bool off = false;  // a call failed: nothing more in this match
    int hosts = 0;
    uintptr_t host = 0;
    Side sides[2];
};
State g;

unsigned long long U(uintptr_t a) { return static_cast<unsigned long long>(a); }

bool Fail(const char* what, const std::string& why) {
    if (!g.off) Log("GHOST_OFF %s: %s (no copy until the next match)", what, why.c_str());
    g.off = true;
    ++g_failures;
    return false;
}

bool Run(const Fn& fn, uintptr_t obj, ue::Parms& p) {
    if (g.off) return false;
    if (!p.Ok()) return Fail(fn.Name(), p.Errors());
    if (!ue::IsLiveObject(obj)) return Fail(fn.Name(), "the object is gone");
    if (!ue::Call(obj, fn.func, p.Data())) return Fail(fn.Name(), "the call faulted");
    return true;
}

// A call with one parameter.
template <class T>
bool Run1(const Fn& fn, uintptr_t obj, const char* name, const T& value) {
    ue::Parms p = fn.proto;
    p.Set(name, value);
    return Run(fn, obj, p);
}

bool SetVisible(uintptr_t c, bool visible) {
    ue::Parms p = g_setVisibility.proto;
    p.Set("bNewVisibility", visible, "BoolProperty");
    p.Set("bPropagateToChildren", true, "BoolProperty");
    return Run(g_setVisibility, c, p);
}

// No shadow, no collision, hidden.
bool Quiet(uintptr_t c) {
    return Run1(g_castShadow, c, "NewCastShadow", false) && Run1(g_collision, c, "NewType", kNoCollision) &&
           SetVisible(c, false);
}

bool SetAsset(uintptr_t c, uintptr_t asset) {
    ue::Parms p = g_setAsset.proto;
    p.Set("NewMesh", asset, "ObjectProperty");
    p.Set("bReinitPose", true, "BoolProperty");
    return Run(g_setAsset, c, p);
}

bool Follow(uintptr_t part, uintptr_t body) {
    ue::Parms p = g_setLeader.proto;
    p.Set("NewLeaderBoneComponent", body, "ObjectProperty");
    p.Set("bForceUpdate", true, "BoolProperty");
    p.Set("bInFollowerShouldTickPose", false, "BoolProperty");
    return Run(g_setLeader, part, p);
}

bool Attach(uintptr_t part, uintptr_t body) {
    ue::Parms p = g_attach.proto;
    p.Set("Parent", body, "ObjectProperty");
    p.Set("SocketName", kNoSocket, "NameProperty");
    p.Set("LocationRule", kSnapToTarget, "EnumProperty");
    p.Set("RotationRule", kSnapToTarget, "EnumProperty");
    p.Set("ScaleRule", kSnapToTarget, "EnumProperty");
    p.Set("bWeldSimulatedBodies", false, "BoolProperty");
    return Run(g_attach, part, p);
}

bool WorldOf(uintptr_t c, Transform& out) {
    ue::Parms p = g_getWorld.proto;
    if (!Run(g_getWorld, c, p)) return false;
    return p.Get("ReturnValue", out) || Fail(g_getWorld.Name(), "no transform");
}

bool PlaceAt(uintptr_t c, const Transform& t) {
    ue::Parms p = g_setWorld.proto;
    p.Set("NewTransform", t, "StructProperty");
    p.Set("bSweep", false, "BoolProperty");
    p.Set("bTeleport", true, "BoolProperty");
    return Run(g_setWorld, c, p);
}

uintptr_t AddComponent(uintptr_t cls, bool manualAttachment) {
    ue::Parms p = g_addComponent.proto;
    p.Set("Class", cls, "ClassProperty");
    p.Set("bManualAttachment", manualAttachment, "BoolProperty");
    p.Set("RelativeTransform", kIdentity, "StructProperty");
    p.Set("bDeferredFinish", false, "BoolProperty");
    uintptr_t c = 0;
    if (!Run(g_addComponent, g.host, p)) return 0;
    if (!p.Get("ReturnValue", c) || !c) Fail(g_addComponent.Name(), "no component");
    return g.off ? 0 : c;
}

// The match's host: a plain actor at the origin with a root, then for each side kPerSide copies, unattached (each is
// put where its fighter stood), their parts attached to them and following their pose. All hidden.
bool SpawnHost() {
    uintptr_t world = fighters::Holding(0) ? fighters::Holding(0) : fighters::Holding(1);
    if (!world) return false;  // no fighter yet: at the next frame
    if (++g.hosts > kMaxHosts) return Fail("host", "spawned too often in this match");
    ue::Parms p = g_spawn.proto;
    p.Set("WorldContextObject", world, "ObjectProperty");
    p.Set("ActorClass", g_actorClass, "ClassProperty");
    p.Set("SpawnTransform", kIdentity, "StructProperty");
    p.Set("CollisionHandlingOverride", kAlwaysSpawn, "EnumProperty");
    p.Set("TransformScaleMethod", kMultiplyWithRoot, "EnumProperty");
    if (!Run(g_spawn, g_statics, p)) return false;
    uintptr_t actor = 0;
    if (!p.Get("ReturnValue", actor) || !actor) return Fail(g_spawn.Name(), "no actor");
    ue::Parms f = g_finish.proto;
    f.Set("Actor", actor, "ObjectProperty");
    f.Set("SpawnTransform", kIdentity, "StructProperty");
    f.Set("TransformScaleMethod", kMultiplyWithRoot, "EnumProperty");
    if (!Run(g_finish, g_statics, f)) return false;
    g.host = actor;
    for (Side& side : g.sides)
        for (Copy& c : side.copies) c = Copy{};
    if (!AddComponent(g_sceneClass, false)) return false;  // the root
    for (Side& side : g.sides)
        for (Copy& c : side.copies) {
            c.body = AddComponent(g_poseableClass, true);
            if (!c.body || !Quiet(c.body)) return false;
            for (uintptr_t& part : c.parts) {
                part = AddComponent(g_poseableClass, true);
                if (!part || !Quiet(part) || !Attach(part, c.body) || !Follow(part, c.body)) return false;
            }
        }
    Log("GHOST_HOST %s = %#llx: %d copies per side, each a body and %zu part slots, hidden", ue::ObjName(actor).c_str(),
        U(actor), kPerSide, kMaxParts);
    return true;
}

// " overrides=2 custom_data=0": what a component has besides its mesh's own materials (the customisation's colours
// come from one of them). -1: this engine has no such property.
std::string Extras(uintptr_t source) {
    const int32_t overrides = g_overridesOffset > 0 ? RdOr<int32_t>(source + g_overridesOffset + 8, -1) : -1;
    const int32_t data = g_customDataOffset > 0 ? RdOr<int32_t>(source + g_customDataOffset + 8, -1) : -1;
    char b[64];
    snprintf(b, sizeof b, " overrides=%d custom_data=%d", overrides, data);  // TArray: pointer, then Num
    return b;
}

// The copy gets the material the source shows in each slot: the customisation's colours, not the mesh's own. With
// `seen`, what was copied for the log: "3 slot(s) [MaterialInstanceDynamic, ...]".
bool CopyMaterials(uintptr_t copy, uintptr_t source, std::string* seen) {
    ue::Parms n = g_numMaterials.proto;
    if (!Run(g_numMaterials, source, n)) return false;
    int32_t count = 0;
    if (!n.Get("ReturnValue", count) || count < 0 || count > kMaxSlots) return Fail(g_numMaterials.Name(), "no count");
    if (seen) *seen += " " + std::to_string(count) + " slot(s)" + Extras(source) + " [";
    for (int32_t i = 0; i < count; ++i) {
        ue::Parms get = g_getMaterial.proto;
        get.Set("ElementIndex", i, "IntProperty");
        uintptr_t m = 0;
        if (!Run(g_getMaterial, source, get)) return false;
        get.Get("ReturnValue", m);
        if (seen) *seen += std::string(i ? ", " : "") + (m ? ue::ClassName(m) : "none");
        if (!m) continue;
        ue::Parms set = g_setMaterial.proto;
        set.Set("ElementIndex", i, "IntProperty");
        set.Set("Material", m, "ObjectProperty");
        if (!Run(g_setMaterial, copy, set)) return false;
    }
    if (seen) *seen += "]";
    return true;
}

// A copy of side s's fighter as it stands now: its meshes, their materials, its pose, where it is.
void Show(int s) {
    fighters::Look look;
    if (!fighters::LookOf(s, look) || look.actor != fighters::Holding(s) || !look.body || !look.bodyAsset ||
        !ue::IsLiveObject(look.body))
        return;  // the fighter's meshes not known yet (the scan follows the start of the match)
    Side& side = g.sides[s];
    const int n = side.next;
    Copy& c = side.copies[n];
    side.next = (n + 1) % kPerSide;
    bool changed = false;
    if (c.bodyAsset != look.bodyAsset) {
        if (!SetAsset(c.body, look.bodyAsset)) return;
        c.bodyAsset = look.bodyAsset;
        changed = true;
    }
    for (size_t i = 0; i < kMaxParts; ++i) {
        const uintptr_t want = i < look.parts.size() ? look.parts[i].asset : 0;
        if (c.partAssets[i] == want) continue;
        if (!SetAsset(c.parts[i], want)) return;
        c.partAssets[i] = want;
        changed = true;
    }
    if (changed)
        for (size_t i = 0; i < kMaxParts; ++i)
            if (c.partAssets[i] && !Follow(c.parts[i], c.body)) return;
    // The materials at every copy: the game may set them after the match starts. The first copy of a side in a match
    // writes what it copied (GHOST_MATERIALS).
    std::string seen;
    std::string* log = side.materialsLogged ? nullptr : &seen;
    if (log) seen = "body";
    if (!CopyMaterials(c.body, look.body, log)) return;
    for (size_t i = 0; i < kMaxParts && i < look.parts.size(); ++i) {
        if (log) seen += "; " + ue::ObjName(look.parts[i].component);
        if (!ue::IsLiveObject(look.parts[i].component)) continue;
        if (!CopyMaterials(c.parts[i], look.parts[i].component, log)) return;
    }
    if (log) {
        side.materialsLogged = true;
        Log("GHOST_MATERIALS P%d %s", s + 1, seen.c_str());
    }
    Transform where{};
    if (!Run1(g_copyPose, c.body, "InComponentToCopy", look.body) || !WorldOf(look.body, where) ||
        !PlaceAt(c.body, where) || !SetVisible(c.body, true))
        return;
    const int frames = settings::Current().ghostFrames;
    c.hideAt = side.frames + static_cast<uint32_t>(frames > 0 ? frames : 1);
    ++g_shown;
    Log("GHOST P%d copy %d shown for %d frames: body and %zu part(s)%s", s + 1, n + 1, frames,
        look.parts.size() < kMaxParts ? look.parts.size() : kMaxParts,
        look.parts.size() > kMaxParts ? " (more parts than slots)" : "");
}

}  // namespace

bool Init(std::string& report) {
    std::vector<std::string> paths = {
        "/Script/Engine.Default__GameplayStatics", "/Script/Engine.Actor",         "/Script/Engine.SceneComponent",
        "/Script/Engine.PoseableMeshComponent",    "/Script/Engine.MeshComponent", "/Script/Engine.PrimitiveComponent"};
    constexpr size_t kFirstFn = 6;  // the functions follow the classes in `paths`
    for (const Fn* fn : kFns) paths.emplace_back(fn->path);
    const std::vector<uintptr_t> found = ue::FindObjects(paths);
    std::string missing;
    for (size_t i = 0; i < paths.size(); ++i)
        if (!found[i]) missing += " " + paths[i];
    if (!missing.empty()) {
        report = "missing:" + missing;
        return false;
    }
    g_statics = found[0];
    g_actorClass = found[1];
    g_sceneClass = found[2];
    g_poseableClass = found[3];
    g_overridesOffset = ue::ParamOffset(found[4], "OverrideMaterials");     // only for the log
    g_customDataOffset = ue::ParamOffset(found[5], "CustomPrimitiveData");  // only for the log
    for (size_t i = 0; i < std::size(kFns); ++i) {
        kFns[i]->func = found[kFirstFn + i];
        kFns[i]->proto = ue::Parms::For(found[kFirstFn + i]);
    }
    char b[160];
    snprintf(b, sizeof b, "%zu functions, %d copies per side | for the log: override materials %#x, custom data %#x",
             std::size(kFns), kPerSide, g_overridesOffset, g_customDataOffset);
    report = b;
    g_ready.store(true, std::memory_order_release);
    return true;
}

void NewMatch() {
    g_match.fetch_add(1);
    g_running = true;
}

std::string MatchLeft() {
    g_running = false;
    char b[96];
    snprintf(b, sizeof b, "copies shown=%llu failures=%llu", static_cast<unsigned long long>(g_shown.exchange(0)),
             static_cast<unsigned long long>(g_failures.exchange(0)));
    return b;
}

void OnFrame(const uintptr_t players[2], const game::Offsets& o, const track::Tracker& tracker, bool callsAllowed) {
    if (!g_ready.load(std::memory_order_acquire)) return;
    const uint32_t match = g_match.load();
    if (match != g.match) {  // a new match: the last host went with its level
        g = State{};
        g.match = match;
    }
    if (!g_running.load() || g.off || !callsAllowed) return;
    const bool on = settings::Current().ghosts;
    if (!g.host || !ue::IsLiveObject(g.host)) {
        if (!on) return;
        g.host = 0;
        if (!SpawnHost()) return;
    }
    for (int s = 0; s < 2; ++s) {
        Side& side = g.sides[s];
        const uint32_t frame = RdOr<uint32_t>(players[s] + o.frame, 0);
        if (frame == side.lastFrame) continue;
        side.lastFrame = frame;
        ++side.frames;
        for (Copy& c : side.copies)
            if (c.hideAt && (side.frames >= c.hideAt || !on)) {
                c.hideAt = 0;
                if (!SetVisible(c.body, false)) return;
            }
        if (on && side.frames >= side.nextTap && track::SidestepTap(tracker.Inputs(s))) {
            side.nextTap = side.frames + kTapGap;
            Show(s);
        }
    }
}

}  // namespace zanzo::ghosts
