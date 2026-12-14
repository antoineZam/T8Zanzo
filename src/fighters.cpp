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
uintptr_t g_meshClass = 0, g_akClass = 0;

// Game thread writes, any thread reads: g_side, g_comps.
std::mutex g_mu;
Actor g_side[2];
Components g_comps[2];
// Game thread only.
uintptr_t g_holder[2];
ULONGLONG g_lastSeen[2];
std::atomic<bool> g_scanWanted[2];

}  // namespace

bool Init(std::string& report) {
    if (!ue::E.fieldName) {
        report = "the FField layout is not known yet (properties cannot be read)";
        return false;
    }
    std::vector<uintptr_t> f = ue::FindObjects({"/Script/Polaris.PolarisCharacterActor", "/Script/Engine.SkeletalMeshComponent",
                                                "/Script/AkAudio.AkComponent"});
    g_meshClass = f[1];
    g_akClass = f[2];
    int off = f[0] ? ue::ParamOffset(f[0], "PlayerNumber") : -1;
    g_playerNumberOffset = off;
    char b[200];
    snprintf(b, sizeof b, "PolarisCharacterActor.PlayerNumber at %#x, SkeletalMeshComponent %s, AkComponent %s", off,
             g_meshClass ? "found" : "MISSING", g_akClass ? "found" : "MISSING");
    report = b;
    return off > 0 && g_meshClass;
}

std::vector<Actor> FindActors() {
    std::vector<Actor> out;
    int n = ue::NumObjects();
    for (int i = 0; i < n; ++i) {
        uintptr_t o = ue::ObjectAt(i);
        if (!o) continue;
        std::string cls = ue::ClassName(o);
        if (cls.rfind("BP_Character_", 0) != 0 || cls.find("_Component") != std::string::npos) continue;
        std::string name = ue::ObjName(o);
        if (name.rfind("Default__", 0) == 0) continue;
        out.push_back({o, name, cls});
    }
    return out;
}

void OnActorEvent(uintptr_t actor) {
    int off = g_playerNumberOffset.load(std::memory_order_relaxed);
    uint32_t flags;
    int32_t side;
    if (off <= 0 || !Rd(actor + ue::kObjFlags, flags) ||
        (flags & (ue::RF_ClassDefaultObject | ue::RF_ArchetypeObject)) || !Rd(actor + off, side) || side < 0 || side > 1)
        return;
    ULONGLONG now = GetTickCount64();
    if (actor == g_holder[side]) {
        g_lastSeen[side] = now;
        return;
    }
    if (g_holder[side] && now - g_lastSeen[side] < 200) return;  // the current one still ticks
    Actor a{actor, ue::ObjName(actor), ue::ClassName(actor)};
    g_holder[side] = actor;
    g_lastSeen[side] = now;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_side[side] = a;
        g_comps[side] = Components{};
    }
    g_scanWanted[side] = true;
    Log("SIDE P%d = %s (%s) = %#llx", side + 1, a.name.c_str(), a.cls.c_str(), static_cast<unsigned long long>(actor));
}

bool SideActor(int side, Actor& out) {
    std::lock_guard<std::mutex> lock(g_mu);
    out = g_side[side];
    return out.obj != 0;
}

void ScanComponents() {
    for (int s = 0; s < 2; ++s) {
        if (!g_scanWanted[s].exchange(false)) continue;
        Actor a;
        if (!SideActor(s, a)) continue;
        Components c;
        c.actor = a.obj;
        int n = ue::NumObjects();
        for (int i = 0; i < n; ++i) {
            uintptr_t o = ue::ObjectAt(i);
            if (!o) continue;
            bool mine = false;
            uintptr_t outer = RdOr<uintptr_t>(o + ue::kObjOuter, 0);
            for (int k = 0; outer && k < 4 && !mine; ++k, outer = RdOr<uintptr_t>(outer + ue::kObjOuter, 0))
                mine = outer == a.obj;
            if (!mine) continue;
            if (g_meshClass && ue::IsA(o, g_meshClass)) c.meshes.push_back(o);
            else if (g_akClass && !c.ak && ue::IsA(o, g_akClass)) c.ak = o;
        }
        // The body's mesh first: the parts (shoes, face, hair...) share its skeleton, so they answer for its sockets
        // too, but a costume can hide or swap them.
        std::stable_partition(c.meshes.begin(), c.meshes.end(),
                              [](uintptr_t m) { return ue::ObjName(m) == "MasterMesh"; });
        std::string names;
        for (uintptr_t m : c.meshes) names += " " + ue::ObjName(m);
        Log("COMPONENTS P%d (%s): %zu skeletal meshes:%s; AkComponent %s", s + 1, a.name.c_str(), c.meshes.size(),
            names.c_str(), c.ak ? ue::ObjName(c.ak).c_str() : "none");
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_side[s].obj == a.obj) g_comps[s] = c;  // still the same actor
    }
}

void RescanComponents(int side) { g_scanWanted[side] = true; }

bool SideComponents(int side, Components& out) {
    std::lock_guard<std::mutex> lock(g_mu);
    out = g_comps[side];
    return out.actor != 0 && out.actor == g_side[side].obj;
}

}  // namespace zanzo::fighters
