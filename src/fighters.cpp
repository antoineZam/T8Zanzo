#include "fighters.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>

#include "log.h"
#include "mem.h"
#include "ue.h"

namespace zanzo::fighters {

namespace {

std::atomic<int> g_playerNumberOffset{-1};
uintptr_t g_meshClass = 0;     // watch thread only
uintptr_t g_fighterClass = 0;  // PolarisCharacterActor; watch thread only

// Game thread writes, watch thread reads.
std::mutex g_mu;
Actor g_side[2];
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
    uintptr_t fighter = FighterClass();
    g_meshClass = ue::FindObjects({"/Script/Engine.SkeletalMeshComponent"})[0];
    int off = fighter ? ue::ParamOffset(fighter, "PlayerNumber") : -1;
    g_playerNumberOffset = off;
    char b[160];
    snprintf(b, sizeof b, "PolarisCharacterActor.PlayerNumber at %#x, SkeletalMeshComponent %s", off,
             g_meshClass ? "found" : "MISSING");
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
        std::vector<uintptr_t> meshes;
        ue::ForEachObject([&](uintptr_t o) {
            bool mine = false;  // the actor is in the outer chain (the component, a part of it...)
            uintptr_t outer = RdOr<uintptr_t>(o + ue::kObjOuter, 0);
            for (int k = 0; outer && k < 4 && !mine; ++k, outer = RdOr<uintptr_t>(outer + ue::kObjOuter, 0))
                mine = outer == a.obj;
            if (mine && ue::IsA(o, g_meshClass)) meshes.push_back(o);
        });
        // The body's mesh first: the parts (shoes, face, hair...) share its skeleton, but a costume can hide or swap
        // them.
        std::stable_partition(meshes.begin(), meshes.end(), [](uintptr_t m) { return ue::ObjName(m) == "MasterMesh"; });
        std::string names;
        for (uintptr_t m : meshes) names += " " + ue::ObjName(m);
        Log("COMPONENTS P%d (%s): %zu skeletal meshes:%s", s + 1, a.name.c_str(), meshes.size(), names.c_str());
    }
}

void RescanAll() {
    for (std::atomic<bool>& wanted : g_scanWanted) wanted = true;
}

}  // namespace zanzo::fighters
