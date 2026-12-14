#include "fighters.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <initializer_list>
#include <mutex>
#include <string>

#include "log.h"
#include "mem.h"
#include "ue.h"

namespace zanzo::fighters {

namespace {

std::atomic<int> g_playerNumberOffset{-1};
uintptr_t g_meshClass = 0;     // watch thread only
uintptr_t g_fighterClass = 0;  // PolarisCharacterActor; watch thread only

// What a ghost will have to copy (J1), logged with the components: each skeletal mesh's asset, the mesh it takes its
// pose from, how it is animated, and the meshes of other actors attached to the fighter (customisation items). Offsets
// read by reflection, -1 when this engine has no such property. Watch thread only.
struct MeshProps {
    int asset = -1;         // SkinnedMeshComponent.SkinnedAsset (UE 5.1+) or .SkeletalMesh (5.0)
    int leader = -1;        // SkinnedMeshComponent.LeaderPoseComponent (5.1+) or .MasterPoseComponent: weak pointer
    int animMode = -1;      // SkeletalMeshComponent.AnimationMode
    int animInstance = -1;  // SkeletalMeshComponent.AnimScriptInstance
    int attachParent = -1;  // SceneComponent.AttachParent
    int staticMesh = -1;    // StaticMeshComponent.StaticMesh
};
MeshProps g_props;
uintptr_t g_staticMeshClass = 0;
constexpr int kMaxAttachedLogged = 32;

// Game thread writes g_side, watch thread g_look; both read.
std::mutex g_mu;
Actor g_side[2];
Look g_look[2];
// Game thread only.
Holder g_holder[2];
std::atomic<bool> g_scanWanted[2];

bool SideActor(int side, Actor& out) {
    std::lock_guard<std::mutex> lock(g_mu);
    out = g_side[side];
    return out.obj != 0;
}

// The fighters' native class, looked up until it is found (watch thread).
uintptr_t FighterClass() {
    if (!g_fighterClass) g_fighterClass = ue::FindObjects({"/Script/Polaris.PolarisCharacterActor"})[0];
    return g_fighterClass;
}

// The offset of the first of `names` that cls declares, -1 if none.
int FirstOffset(uintptr_t cls, std::initializer_list<const char*> names) {
    for (const char* n : names)
        if (int o = cls ? ue::ParamOffset(cls, n) : -1; o > 0) return o;
    return -1;
}

// The actor is in o's outer chain (o is the actor's component, or a part of one).
bool OwnedBy(uintptr_t o, uintptr_t actor) {
    uintptr_t outer = RdOr<uintptr_t>(o + ue::kObjOuter, 0);
    for (int k = 0; outer && k < 4; ++k, outer = RdOr<uintptr_t>(outer + ue::kObjOuter, 0))
        if (outer == actor) return true;
    return false;
}

// The actor's own component that comp hangs from, through its attach parents (0 if none): a customisation item is
// an actor of its own, attached to one of the fighter's components.
uintptr_t HangsFrom(uintptr_t comp, uintptr_t actor) {
    if (g_props.attachParent <= 0) return 0;
    uintptr_t p = RdOr<uintptr_t>(comp + g_props.attachParent, 0);
    for (int k = 0; Plausible(p) && k < 8; ++k, p = RdOr<uintptr_t>(p + g_props.attachParent, 0))
        if (OwnedBy(p, actor)) return p;
    return 0;
}

std::string NameOrDash(uintptr_t o) { return Plausible(o) ? ue::ObjName(o) : std::string("-"); }

// The mesh a skeletal mesh component takes its pose from (its leader pose component), 0 if none.
uintptr_t LeaderOf(uintptr_t m) {
    if (g_props.leader <= 0) return 0;
    int32_t weak[2] = {};  // TWeakObjectPtr: ObjectIndex, ObjectSerialNumber (0, 0 when null)
    return SafeCopy(weak, m + g_props.leader, sizeof weak) && weak[0] > 0 && weak[0] < ue::NumObjects() && weak[1] != 0
               ? ue::ObjectAt(weak[0])
               : 0;
}

uintptr_t AssetOf(uintptr_t m) { return g_props.asset > 0 ? RdOr<uintptr_t>(m + g_props.asset, 0) : 0; }

// "MasterMesh asset=SK_... leader=- anim_mode=2 anim_instance=-": what the log says about one mesh component.
std::string Describe(uintptr_t m, bool skeletal) {
    std::string out = ue::ObjName(m);
    const int assetOffset = skeletal ? g_props.asset : g_props.staticMesh;
    if (assetOffset > 0) out += " asset=" + NameOrDash(RdOr<uintptr_t>(m + assetOffset, 0));
    if (!skeletal) return out;
    if (g_props.leader > 0) out += " leader=" + NameOrDash(LeaderOf(m));
    if (g_props.animMode > 0) out += " anim_mode=" + std::to_string(RdOr<uint8_t>(m + g_props.animMode, 255));
    if (g_props.animInstance > 0) {
        uintptr_t instance = RdOr<uintptr_t>(m + g_props.animInstance, 0);
        out += " anim_instance=" + (Plausible(instance) ? ue::ClassName(instance) : std::string("-"));
    }
    return out;
}

}  // namespace

Holder::Seen Holder::See(const Identity& id, uint64_t nowMs) {
    if (id == id_) {
        lastSeen_ = nowMs;
        return Seen::Holder;
    }
    if (id_.obj && id.obj != id_.obj && nowMs - lastSeen_ < kHoldMs) return Seen::Busy;  // the holder still ticks
    id_ = id;
    lastSeen_ = nowMs;
    return Seen::Taken;
}

bool Init(std::string& report) {
    if (!ue::E.fieldName) {
        report = "the FField layout is not known yet (properties cannot be read)";
        return false;
    }
    const uintptr_t fighter = FighterClass();
    const std::vector<uintptr_t> f =
        ue::FindObjects({"/Script/Engine.SkeletalMeshComponent", "/Script/Engine.SkinnedMeshComponent",
                         "/Script/Engine.SceneComponent", "/Script/Engine.StaticMeshComponent"});
    const uintptr_t skeletal = f[0], skinned = f[1], scene = f[2], staticMesh = f[3];
    g_meshClass = skeletal;
    int off = fighter ? ue::ParamOffset(fighter, "PlayerNumber") : -1;
    g_playerNumberOffset = off;
    // Only for the log: their absence stops nothing.
    g_props.asset = FirstOffset(skinned, {"SkinnedAsset", "SkeletalMesh"});
    g_props.leader = FirstOffset(skinned, {"LeaderPoseComponent", "MasterPoseComponent"});
    g_props.animMode = FirstOffset(skeletal, {"AnimationMode"});
    g_props.animInstance = FirstOffset(skeletal, {"AnimScriptInstance"});
    g_props.attachParent = FirstOffset(scene, {"AttachParent"});
    g_props.staticMesh = FirstOffset(staticMesh, {"StaticMesh"});
    g_staticMeshClass = staticMesh;
    char b[320];
    snprintf(b, sizeof b,
             "PolarisCharacterActor.PlayerNumber at %#x, SkeletalMeshComponent %s | for the component log: mesh "
             "asset %#x, pose leader %#x, animation mode %#x, animation instance %#x, attach parent %#x, static mesh "
             "%#x",
             off, g_meshClass ? "found" : "MISSING", g_props.asset, g_props.leader, g_props.animMode,
             g_props.animInstance, g_props.attachParent, g_props.staticMesh);
    report = b;
    return off > 0 && g_meshClass;
}

std::vector<Actor> FindActors() {
    std::vector<Actor> out;
    const uintptr_t fighter = FighterClass();
    if (!fighter) return out;
    ue::ForEachObject([&](uintptr_t o) {
        if (!ue::IsA(o, fighter)) return;
        std::string name = ue::ObjName(o);
        if (!name.starts_with("Default__")) out.push_back({o, name, ue::ClassName(o)});
    });
    return out;
}

void OnActorEvent(uintptr_t actor) {
    int off = g_playerNumberOffset.load(std::memory_order_relaxed);
    uint32_t flags;
    int32_t side;
    Identity id;
    id.obj = actor;
    if (off <= 0 || !Rd(actor + ue::kObjFlags, flags) ||
        (flags & (ue::RF_ClassDefaultObject | ue::RF_ArchetypeObject)) || !Rd(actor + off, side) || side < 0 ||
        side > 1 || !Rd(actor + ue::kObjIndex, id.index) || !Rd(actor + ue::kObjName, id.name))
        return;
    if (g_holder[side].See(id, GetTickCount64()) != Holder::Seen::Taken) return;
    Actor a{actor, ue::ObjName(actor), ue::ClassName(actor)};
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_side[side] = a;
    }
    g_scanWanted[side] = true;
    Log("SIDE P%d = %s (%s) = %#llx", side + 1, a.name.c_str(), a.cls.c_str(), static_cast<unsigned long long>(actor));
}

void ScanComponents() {
    if (!g_meshClass) return;  // Init not done yet: the scans wait for it
    for (int s = 0; s < 2; ++s) {
        Actor a;
        if (!g_scanWanted[s].exchange(false) || !SideActor(s, a)) continue;
        std::vector<uintptr_t> meshes, rigid;  // the actor's own skeletal and static mesh components
        struct Attached {
            uintptr_t comp, from;  // a mesh of another actor, the fighter's component it hangs from
            bool skeletal;
        };
        std::vector<Attached> attached;
        ue::ForEachObject([&](uintptr_t o) {
            const bool skeletal = ue::IsA(o, g_meshClass);
            if (!skeletal && !(g_staticMeshClass && ue::IsA(o, g_staticMeshClass))) return;
            if (OwnedBy(o, a.obj)) {
                (skeletal ? meshes : rigid).push_back(o);
            } else if (uintptr_t from = HangsFrom(o, a.obj)) {
                attached.push_back({o, from, skeletal});
            }
        });
        // The body's mesh first: the parts (shoes, face, hair...) share its skeleton, but a costume can hide or swap
        // them.
        std::stable_partition(meshes.begin(), meshes.end(), [](uintptr_t m) { return ue::ObjName(m) == "MasterMesh"; });
        Look look;  // what a copy takes: the MasterMesh and the parts that follow its pose
        look.actor = a.obj;
        if (!meshes.empty() && ue::ObjName(meshes[0]) == "MasterMesh") {
            look.body = meshes[0];
            look.bodyAsset = AssetOf(look.body);
            for (uintptr_t m : meshes)
                if (m != look.body && LeaderOf(m) == look.body) look.parts.push_back({m, AssetOf(m)});
            for (uintptr_t m : rigid)
                if (uintptr_t mesh = g_props.staticMesh > 0 ? RdOr<uintptr_t>(m + g_props.staticMesh, 0) : 0)
                    look.rigid.push_back({m, mesh});
        }
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_look[s] = look;
        }
        std::string names;
        for (uintptr_t m : meshes) names += " " + ue::ObjName(m);
        Log("COMPONENTS P%d (%s): %zu skeletal meshes:%s; %zu static meshes; %zu meshes of other actors attached",
            s + 1, a.name.c_str(), meshes.size(), names.c_str(), rigid.size(), attached.size());
        for (uintptr_t m : meshes) Log("MESH P%d skeletal %s", s + 1, Describe(m, true).c_str());
        for (uintptr_t m : rigid) Log("MESH P%d static %s", s + 1, Describe(m, false).c_str());
        int logged = 0;
        for (const Attached& at : attached) {
            if (++logged > kMaxAttachedLogged) break;
            uintptr_t owner = RdOr<uintptr_t>(at.comp + ue::kObjOuter, 0);
            Log("ATTACHED P%d %s %s of %s (%s), hangs from %s", s + 1, at.skeletal ? "skeletal" : "static",
                Describe(at.comp, at.skeletal).c_str(), NameOrDash(owner).c_str(),
                Plausible(owner) ? ue::ClassName(owner).c_str() : "-", ue::ObjName(at.from).c_str());
        }
    }
}

void RescanAll() {
    for (std::atomic<bool>& wanted : g_scanWanted) wanted = true;
}

uintptr_t Holding(int side) { return side == 0 || side == 1 ? g_holder[side].Obj() : 0; }

bool LookOf(int side, Look& out) {
    if (side != 0 && side != 1) return false;
    std::lock_guard<std::mutex> lock(g_mu);
    out = g_look[side];
    return out.actor != 0;
}

}  // namespace zanzo::fighters
