#include "ghosts.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "fighters.h"
#include "log.h"
#include "materials.h"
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
constexpr uint64_t kNoName = 0;           // FName NAME_None (no socket, no object name)
// The ghost material (J2) is a MaterialInstanceDynamic on a base the game draws on animated meshes (the effect
// materials are not built for them: tried in game, drawn grey and opaque). Which base, and the names of its colour,
// opacity and other parameters, come from Zanzo.ini (ghost_base, ghost_*_params, ghost_scalars): see GhostLook.
struct LinearColor {
    float r, g, b, a;
};
constexpr int kPerSide = 3;              // copies per side, used in turn
constexpr size_t kMaxParts = 8;          // costume parts per copy (seen in game: 4 to 5 follow the body)
constexpr size_t kMaxRigid = 4;          // rigid pieces per copy (seen in game: 2 to 3: glasses, accessories)
constexpr int32_t kMaxCustomData = 256;  // floats of one component's custom data: more is not plausible
constexpr uint32_t kTapGap = 10;         // frames between two copies of one side
constexpr int kMaxHosts = 3;             // hosts spawned in one match before giving up

// A game function: found once by the watch thread with its empty parameters, which the game thread copies per call.
// An optional one may be missing (func 0): what it does is then skipped.
struct Fn {
    const char* path;
    uintptr_t func = 0;
    ue::Parms proto;  // set by Init (a static initialised without allocating: it cannot throw)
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
Fn* const kFns[] = {
    &g_spawn,        &g_finish,      &g_addComponent, &g_copyPose,      &g_setAsset,      &g_setLeader,
    &g_getWorld,     &g_setWorld,    &g_attach,       &g_setVisibility, &g_castShadow,    &g_collision,
    &g_numMaterials, &g_getMaterial, &g_setMaterial,  &g_setCustomData, &g_setStaticMesh, &g_setDefaultCustomData,
    &g_createMid,    &g_setScalar,   &g_setVector};

// Written by Init before g_ready; read by the game thread after it.
uintptr_t g_statics, g_actorClass, g_sceneClass, g_poseableClass, g_staticMeshClass, g_materialStatics;

// The ghost material as the settings name it: its base, found among the loaded materials, and its parameters, found
// in the name pool (a name is there once a loaded material has it). Resolved on the watch thread (both searches read
// the whole object array or name pool), read by the game thread.
struct GhostLook {
    const settings::Settings* settings = nullptr;  // what it was resolved from
    uintptr_t base = 0;                            // ghost_base, found by its name (0: not loaded)
    int baseNumber = 0;                            // its number in the log's MAT_ lines, 0 if it has none
    std::vector<ue::FName> colors, opacities;
    std::vector<std::pair<ue::FName, float>> scalars;
    std::string report;  // for the log (GHOST_PARAMS)
};
std::atomic<const GhostLook*> g_look{nullptr};
std::mutex g_lookMu;                              // ResolveLook
std::vector<std::unique_ptr<GhostLook>> g_looks;  // every look published, kept alive for the game thread
int g_overridesOffset = -1;                       // MeshComponent.OverrideMaterials (for the log)
int g_customDataOffset = -1;                      // PrimitiveComponent.CustomPrimitiveData: the defaults
int g_customDataInternalOffset = -1;              // PrimitiveComponent.CustomPrimitiveDataInternal: the values in use
// MaterialInstance: its parent and its parameter arrays (TArray: pointer, then Num), for the diagnosis.
int g_miParent = -1, g_miScalars = -1, g_miVectors = -1, g_miTextures = -1;
constexpr int32_t kMaxSlots = 64;  // material slots of one mesh: more is not plausible
std::atomic<bool> g_ready{false};
std::atomic<uint32_t> g_match{0};    // +1 at each match start
std::atomic<bool> g_running{false};  // from a match start to leaving the match
std::atomic<uint64_t> g_shown{0}, g_failures{0};

// ---- game thread only -------------------------------------------------------------------------------------------
struct Copy {
    uintptr_t body = 0, parts[kMaxParts] = {}, rigid[kMaxRigid] = {};
    uintptr_t bodyAsset = 0, partAssets[kMaxParts] = {}, rigidAssets[kMaxRigid] = {};
    uint32_t hideAt = 0;  // the side's frame count at which it is hidden; 0: hidden
    // J2: the copy's own ghost material (a MID on the chosen parent), what its slots hold, and its fade.
    uintptr_t mid = 0, midParent = 0, applied = 0;  // applied: the material on every slot, 0 for the fighter's own
    // The look the MID was made for: a new look (an ini save, a match start) gets a new MID, so a parameter left out
    // of the ini since is not kept at the value it was given.
    const GhostLook* midLook = nullptr;
    uint32_t shownAt = 0, life = 1;  // the side's frame count when shown, how many frames it stays
    float opacity = 0;               // when shown
};
struct Side {
    Copy copies[kPerSide];
    int next = 0;
    uint32_t lastFrame = 0, frames = 0, nextTap = 0;
    bool materialsLogged = false;  // GHOST_MATERIALS written for this side in this match
    std::string lookLogged;        // the ghost_material and ghost_base last said in the log (GHOST_LOOK)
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
    p.Set("SocketName", kNoName, "NameProperty");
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
            for (uintptr_t& piece : c.rigid) {
                piece = AddComponent(g_staticMeshClass, true);
                if (!piece || !Quiet(piece) || !Attach(piece, c.body)) return false;
            }
        }
    Log("GHOST_HOST %s = %#llx: %d copies per side, each a body, %zu part slots and %zu rigid piece slots, hidden",
        ue::ObjName(actor).c_str(), U(actor), kPerSide, kMaxParts, kMaxRigid);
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
            ue::Parms p = k.fn->proto;
            p.Set("DataIndex", i, "IntProperty");
            p.Set("Value", values[i], "FloatProperty");
            if (!Run(*k.fn, copy, p)) return false;
        }
    }
    return true;
}

// The copy gets what the source shows in each material slot, then its custom data: the customisation's colours, not
// the mesh's own. With `seen`, what was copied for the log: "3 slot(s) overrides=3 [MaterialInstanceDynamic, ...]
// custom_data=12 (...) defaults=0".
// " (parent M_..., scalars 3, vectors 5, textures 2)": what a material instance carries, for the diagnosis. The
// parent chain is followed while it is an instance, up to the base material.
std::string MaterialInfo(uintptr_t m) {
    std::string parents;
    uintptr_t p = m;
    for (int depth = 0; g_miParent > 0 && depth < 8; ++depth) {
        p = RdOr<uintptr_t>(p + g_miParent, 0);
        if (!Plausible(p)) break;
        parents += (depth ? " < " : "") + ue::ObjName(p);
    }
    auto count = [&](int offset) { return offset > 0 ? RdOr<int32_t>(m + offset + 8, -1) : -1; };
    char b[96];
    snprintf(b, sizeof b, ", scalars %d, vectors %d, textures %d)", count(g_miScalars), count(g_miVectors),
             count(g_miTextures));
    return " (parent " + (parents.empty() ? std::string("-") : parents) + b;
}

bool CopyMaterials(uintptr_t copy, uintptr_t source, std::string* seen) {
    ue::Parms n = g_numMaterials.proto;
    if (!Run(g_numMaterials, source, n)) return false;
    int32_t count = 0;
    if (!n.Get("ReturnValue", count) || count < 0 || count > kMaxSlots) return Fail(g_numMaterials.Name(), "no count");
    if (seen) {
        const int32_t overrides = g_overridesOffset > 0 ? RdOr<int32_t>(source + g_overridesOffset + 8, -1) : -1;
        *seen += " " + std::to_string(count) + " slot(s) overrides=" + std::to_string(overrides) + " [";
    }
    for (int32_t i = 0; i < count; ++i) {
        ue::Parms get = g_getMaterial.proto;
        get.Set("ElementIndex", i, "IntProperty");
        uintptr_t m = 0;
        if (!Run(g_getMaterial, source, get)) return false;
        get.Get("ReturnValue", m);
        if (seen)
            *seen +=
                std::string(i ? ", " : "") + (m ? ue::ClassName(m) : "none") + (i == 0 && m ? MaterialInfo(m) : "");
        if (!m) continue;
        ue::Parms set = g_setMaterial.proto;
        set.Set("ElementIndex", i, "IntProperty");
        set.Set("Material", m, "ObjectProperty");
        if (!Run(g_setMaterial, copy, set)) return false;
    }
    if (seen) *seen += "]";
    return CopyCustomData(copy, source, seen);
}

// A long text in lines of at most kChunk characters, each with the prefix.
void LogLong(const std::string& prefix, const std::string& text) {
    constexpr size_t kChunk = 3500;
    for (size_t at = 0, part = 1; at < text.size() || at == 0; at += kChunk, ++part) {
        Log("%s%s%s", prefix.c_str(), part > 1 ? "(more) " : "", text.substr(at, kChunk).c_str());
        if (text.empty()) break;
    }
}

// Every slot of the copy's piece takes the same material (the copy's ghost material).
bool SetAllMaterials(uintptr_t copy, uintptr_t material) {
    ue::Parms n = g_numMaterials.proto;
    if (!Run(g_numMaterials, copy, n)) return false;
    int32_t count = 0;
    if (!n.Get("ReturnValue", count) || count < 0 || count > kMaxSlots) return Fail(g_numMaterials.Name(), "no count");
    for (int32_t i = 0; i < count; ++i) {
        ue::Parms set = g_setMaterial.proto;
        set.Set("ElementIndex", i, "IntProperty");
        set.Set("Material", material, "ObjectProperty");
        if (!Run(g_setMaterial, copy, set)) return false;
    }
    return true;
}

bool SetScalar(uintptr_t mid, const ue::FName& name, float value) {
    ue::Parms p = g_setScalar.proto;
    p.Set("ParameterName", name, "NameProperty");
    p.Set("Value", value, "FloatProperty");
    return Run(g_setScalar, mid, p);
}

bool SetVector(uintptr_t mid, const ue::FName& name, const LinearColor& value) {
    ue::Parms p = g_setVector.proto;
    p.Set("ParameterName", name, "NameProperty");
    p.Set("Value", value, "StructProperty");
    return Run(g_setVector, mid, p);
}

// A MaterialInstanceDynamic on `parent`, kept by the host (its outer).
uintptr_t CreateMid(uintptr_t parent) {
    ue::Parms p = g_createMid.proto;
    p.Set("WorldContextObject", g.host, "ObjectProperty");
    p.Set("Parent", parent, "ObjectProperty");
    p.Set("OptionalName", kNoName, "NameProperty");
    p.Set("CreationFlags", uint8_t{0}, "EnumProperty");
    if (!Run(g_createMid, g_materialStatics, p)) return 0;
    uintptr_t mid = 0;
    if (!p.Get("ReturnValue", mid) || !mid) Fail(g_createMid.Name(), "no material instance");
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
        name = st.ghostBase;
        material = look.base;
        number = look.baseNumber;
        known = material != 0;
    } else if (pick > 0) {
        known = materials::Candidate(pick, material, name);
    }
    const bool live = known && ue::IsLiveObject(material);
    const std::string key = std::to_string(pick) + (pick == 0 ? "|" + st.ghostBase : "") + (live ? "" : "|-");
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
                      : (pick == 0 ? "ghost_base '" + name + "' is not loaded (no fighter of this match has it?)"
                                   : "this number is not in this session's MAT_ lines")
                            .c_str());
    }
    return live ? material : 0;
}

// The ghost's colour and the other parameters the settings name, on the copy's material; its opacity, `opacity`.
bool Paint(uintptr_t mid, const GhostLook& look, float opacity) {
    const settings::Settings& st = *look.settings;
    const LinearColor colour{st.ghostRed, st.ghostGreen, st.ghostBlue, 1.0F};
    for (const ue::FName& n : look.colors)
        if (!SetVector(mid, n, colour)) return false;
    for (const auto& [n, value] : look.scalars)
        if (!SetScalar(mid, n, value)) return false;
    for (const ue::FName& n : look.opacities)
        if (!SetScalar(mid, n, opacity)) return false;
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
    for (size_t i = 0; i < kMaxRigid; ++i) {
        const uintptr_t want = i < look.rigid.size() ? look.rigid[i].asset : 0;
        if (c.rigidAssets[i] == want) continue;
        if (!Run1(g_setStaticMesh, c.rigid[i], "NewMesh", want)) return;
        c.rigidAssets[i] = want;
        changed = true;
    }
    const settings::Settings& st = settings::Current();
    const GhostLook& paint = *g_look.load(std::memory_order_acquire);
    if (const uintptr_t parent = GhostParent(side, s, paint)) {  // J2: the copy's own ghost material on every slot
        if (c.midParent != parent || c.midLook != &paint || !ue::IsLiveObject(c.mid)) {
            c.mid = CreateMid(parent);
            if (!c.mid) return;
            c.midParent = parent;
            c.midLook = &paint;
            c.applied = 0;
        }
        if (c.applied != c.mid || changed) {
            if (!SetAllMaterials(c.body, c.mid)) return;
            for (size_t i = 0; i < kMaxParts && i < look.parts.size(); ++i)
                if (!SetAllMaterials(c.parts[i], c.mid)) return;
            for (size_t i = 0; i < kMaxRigid && i < look.rigid.size(); ++i)
                if (!SetAllMaterials(c.rigid[i], c.mid)) return;
            c.applied = c.mid;
        }
        if (!Paint(c.mid, paint, st.ghostOpacity)) return;
        c.opacity = st.ghostOpacity;
    } else {
        c.applied = 0;
        // The fighter's materials at every copy: the game may set them after the match starts. The first copy of a
        // side in a match writes what it copied (GHOST_MATERIALS).
        std::string seen;
        std::string* log = side.materialsLogged ? nullptr : &seen;
        if (log) seen = "body";
        if (!CopyMaterials(c.body, look.body, log)) return;
        for (size_t i = 0; i < kMaxParts && i < look.parts.size(); ++i) {
            if (log) seen += "; " + ue::ObjName(look.parts[i].component);
            if (!ue::IsLiveObject(look.parts[i].component)) continue;
            if (!CopyMaterials(c.parts[i], look.parts[i].component, log)) return;
        }
        for (size_t i = 0; i < kMaxRigid && i < look.rigid.size(); ++i) {
            if (log) seen += "; " + ue::ObjName(look.rigid[i].component);
            if (!ue::IsLiveObject(look.rigid[i].component)) continue;
            if (!CopyMaterials(c.rigid[i], look.rigid[i].component, log)) return;
        }
        if (log) {
            side.materialsLogged = true;
            LogLong("GHOST_MATERIALS P" + std::to_string(s + 1) + " ", seen);
        }
    }
    // The pose and the place: the body where the MasterMesh is, each rigid piece where its original is (they hang
    // from sockets of the fighter, not from the copy's bones).
    Transform where{};
    if (!Run1(g_copyPose, c.body, "InComponentToCopy", look.body) || !WorldOf(look.body, where) ||
        !PlaceAt(c.body, where))
        return;
    for (size_t i = 0; i < kMaxRigid && i < look.rigid.size(); ++i) {
        if (!ue::IsLiveObject(look.rigid[i].component)) continue;
        Transform at{};
        if (!WorldOf(look.rigid[i].component, at) || !PlaceAt(c.rigid[i], at)) return;
    }
    if (!SetVisible(c.body, true)) return;
    const int frames = st.ghostFrames;
    c.life = static_cast<uint32_t>(frames > 0 ? frames : 1);
    c.shownAt = side.frames;
    c.hideAt = side.frames + c.life;
    ++g_shown;
    const size_t parts = look.parts.size() < kMaxParts ? look.parts.size() : kMaxParts;
    const size_t rigid = look.rigid.size() < kMaxRigid ? look.rigid.size() : kMaxRigid;
    Log("GHOST P%d copy %d shown for %d frames: body, %zu part(s), %zu rigid piece(s)%s", s + 1, n + 1, frames, parts,
        rigid, look.parts.size() > kMaxParts || look.rigid.size() > kMaxRigid ? " (more than the slots)" : "");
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
    look->base = st.ghostBase.empty() ? 0 : materials::Find(st.ghostBase, look->baseNumber);
    look->report = "ghost_base '" + st.ghostBase + "' " +
                   (look->base ? "loaded (#" + std::to_string(look->baseNumber) + ")" : "NOT loaded") +
                   ", ghost_material " + std::to_string(st.ghostMaterial) +
                   " | parameters found:" + (found.empty() ? " none" : found) +
                   (missing.empty() ? "" : " | NOT in the name pool (no material loaded has them):" + missing);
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
                                      "/Script/Engine.MaterialInstance",
                                      "/Script/Engine.Default__KismetMaterialLibrary"};
    constexpr size_t kFirstFn = 9;  // the functions follow the classes in `paths`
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
    g_miParent = ue::ParamOffset(found[7], "Parent");  // the diagnosis only
    g_miScalars = ue::ParamOffset(found[7], "ScalarParameterValues");
    g_miVectors = ue::ParamOffset(found[7], "VectorParameterValues");
    g_miTextures = ue::ParamOffset(found[7], "TextureParameterValues");
    g_materialStatics = found[8];
    for (size_t i = 0; i < std::size(kFns); ++i) {
        kFns[i]->func = found[kFirstFn + i];
        kFns[i]->proto = ue::Parms::For(found[kFirstFn + i]);
    }
    char b[256];
    snprintf(b, sizeof b,
             "%zu functions, %d copies per side | override materials %#x, custom data in use %#x, defaults %#x%s%s",
             std::size(kFns), kPerSide, g_overridesOffset, g_customDataInternalOffset, g_customDataOffset,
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
        const settings::Settings& st = settings::Current();
        for (Copy& c : side.copies) {
            if (c.hideAt && (side.frames >= c.hideAt || !on)) {
                c.hideAt = 0;
                if (!SetVisible(c.body, false)) return;
            } else if (c.hideAt && c.applied && c.applied == c.mid && st.ghostFade) {
                // the ghost fades: its opacity from what it had when shown down to 0 when it goes
                const float left = 1.0F - static_cast<float>(side.frames - c.shownAt) / static_cast<float>(c.life);
                for (const ue::FName& n : c.midLook->opacities)  // the names its MID was painted with
                    if (!SetScalar(c.mid, n, c.opacity * (left > 0 ? left : 0))) return;
            }
        }
        if (on && side.frames >= side.nextTap && track::SidestepTap(tracker.Inputs(s))) {
            side.nextTap = side.frames + kTapGap;
            Show(s);
        }
    }
}

}  // namespace zanzo::ghosts
