#include "materials.h"

#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "fighters.h"
#include "log.h"
#include "mem.h"
#include "ue.h"

namespace zanzo::materials {

namespace {

// Watch thread only.
bool g_init = false;
uintptr_t g_materialClass = 0, g_instanceClass = 0;
int g_blendMode = -1, g_domain = -1, g_shadingModel = -1;  // Material
int g_parent = -1, g_scalars = -1, g_vectors = -1;         // MaterialInstance
int g_scalarStride = 0, g_vectorStride = 0;                // sizes of ScalarParameterValue, VectorParameterValue
int g_overlay = -1;                                        // MeshComponent.OverlayMaterial
std::map<uintptr_t, int> g_bases;                          // translucent base materials logged, with their number
std::set<uintptr_t> g_instances;                           // instances looked at
std::set<uintptr_t> g_overlays;                            // overlay materials seen
std::map<uintptr_t, uintptr_t> g_lastOverlay;              // component -> its overlay material last logged
bool g_inventoryWanted = false;                            // a new overlay: inventory again at the next tick
constexpr size_t kMaxLines = 1500;                         // MAT_ lines per inventory

// The numbered candidates, bases and instances (one count): the watch thread adds, any thread reads.
struct Numbered {
    uintptr_t material = 0;
    std::string name;
};
std::mutex g_mu;
std::map<int, Numbered> g_numbered;
int g_nextNumber = 1;

int Number(uintptr_t material) {
    std::lock_guard<std::mutex> lock(g_mu);
    const int n = g_nextNumber++;
    g_numbered[n] = {material, ue::ObjName(material)};
    return n;
}

const char* BlendName(int blend) {
    static const char* const kNames[] = {"Opaque",   "Masked",         "Translucent", "Additive",
                                         "Modulate", "AlphaComposite", "AlphaHoldout"};
    return blend >= 0 && blend < 7 ? kNames[blend] : "?";
}

bool Init() {
    if (g_init) return true;
    const std::vector<uintptr_t> f = ue::FindObjects(
        {"/Script/Engine.Material", "/Script/Engine.MaterialInstance", "/Script/Engine.ScalarParameterValue",
         "/Script/Engine.VectorParameterValue", "/Script/Engine.MeshComponent"});
    if (!f[0] || !f[1]) return false;
    g_materialClass = f[0];
    g_instanceClass = f[1];
    g_blendMode = ue::ParamOffset(f[0], "BlendMode");
    g_domain = ue::ParamOffset(f[0], "MaterialDomain");
    g_shadingModel = ue::ParamOffset(f[0], "ShadingModel");
    g_parent = ue::ParamOffset(f[1], "Parent");
    g_scalars = ue::ParamOffset(f[1], "ScalarParameterValues");
    g_vectors = ue::ParamOffset(f[1], "VectorParameterValues");
    auto stride = [](uintptr_t s) {
        const int n = s ? RdOr<int32_t>(s + ue::kStructSize, 0) : 0;
        return n >= 8 && n <= 256 ? n : 0;
    };
    g_scalarStride = stride(f[2]);
    g_vectorStride = stride(f[3]);
    g_overlay = f[4] ? ue::ParamOffset(f[4], "OverlayMaterial") : -1;
    g_init = g_blendMode > 0 && g_parent > 0;
    return g_init;
}

uint8_t Blend(uintptr_t material) { return RdOr<uint8_t>(material + g_blendMode, 255); }

// The base material under a material (itself if it is one), following the instances' parents.
uintptr_t BaseOf(uintptr_t m) {
    for (int depth = 0; Plausible(m) && depth < 8; ++depth) {
        if (ue::IsA(m, g_materialClass)) return m;
        m = RdOr<uintptr_t>(m + g_parent, 0);
    }
    return 0;
}

// "Opacity, Color, ...": the parameter names in an instance's scalar or vector values (the name leads each entry).
std::string Names(uintptr_t mi, int offset, int stride) {
    if (offset <= 0 || stride <= 0) return "?";
    const uintptr_t data = RdOr<uintptr_t>(mi + offset, 0);
    const int32_t n = RdOr<int32_t>(mi + offset + 8, 0);
    if (n <= 0 || !Plausible(data)) return "";
    std::string out;
    for (int32_t i = 0; i < n && i < 48; ++i) {
        uint32_t name[2];
        std::string s;
        if (!SafeCopy(name, data + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(stride), sizeof name) ||
            !ue::NameOf(name[0], name[1], s))
            s = "?";
        out += (i ? ", " : "") + s;
    }
    if (n > 48) out += ", ...";
    return out;
}

// "MI_x (MaterialInstanceConstant) < MI_y < M_z, Translucent": a material and what it is made from.
std::string Describe(uintptr_t m) {
    std::string out = ue::ObjName(m) + " (" + ue::ClassName(m) + ")";
    uintptr_t p = m;
    for (int depth = 0; depth < 8 && !ue::IsA(p, g_materialClass); ++depth) {
        p = RdOr<uintptr_t>(p + g_parent, 0);
        if (!Plausible(p)) break;
        out += " < " + ue::ObjName(p);
    }
    const uintptr_t base = BaseOf(m);
    out += std::string(", ") + (base ? BlendName(Blend(base)) : "no base");
    if (auto it = g_bases.find(base); it != g_bases.end()) out += ", base #" + std::to_string(it->second);
    return out;
}

}  // namespace

void LogInventory(std::string& report) {
    if (!Init()) {
        report = "the material classes or their properties were not found";
        return;
    }
    std::vector<uintptr_t> bases, instances;
    ue::ForEachObject([&](uintptr_t o) {
        if (ue::IsA(o, g_materialClass)) {
            const uint8_t blend = Blend(o);
            const uint8_t domain = g_domain > 0 ? RdOr<uint8_t>(o + g_domain, 255) : 0;  // 0: a surface
            if (!g_bases.contains(o) && blend >= 2 && blend <= 5 && domain == 0 &&
                !ue::ObjName(o).starts_with("Default__"))
                bases.push_back(o);
        } else if (ue::IsA(o, g_instanceClass) && !g_instances.contains(o)) {
            instances.push_back(o);
        }
    });
    size_t lines = 0, newInstances = 0;
    for (uintptr_t b : bases) {
        const int n = Number(b);
        g_bases[b] = n;
        if (++lines <= kMaxLines)
            Log("MAT_BASE #%d %s blend=%s shading=%u", n, ue::ObjName(b).c_str(), BlendName(Blend(b)),
                g_shadingModel > 0 ? RdOr<uint8_t>(b + g_shadingModel, 255) : 255u);
    }
    for (uintptr_t mi : instances) {
        g_instances.insert(mi);
        if (!g_bases.contains(BaseOf(mi))) continue;  // made from an opaque or masked base
        ++newInstances;
        const int n = Number(mi);
        if (++lines <= kMaxLines)
            Log("MAT_INSTANCE #%d %s | scalars [%s] | vectors [%s]", n, Describe(mi).c_str(),
                Names(mi, g_scalars, g_scalarStride).c_str(), Names(mi, g_vectors, g_vectorStride).c_str());
    }
    char b[200];
    snprintf(b, sizeof b, "%zu translucent base material(s) (%zu new), %zu new instance(s) of them%s", g_bases.size(),
             bases.size(), newInstances, lines > kMaxLines ? " (the log stops at 1500 lines per inventory)" : "");
    report = b;
}

bool Candidate(int n, uintptr_t& material, std::string& name) {
    std::lock_guard<std::mutex> lock(g_mu);
    auto it = g_numbered.find(n);
    if (it == g_numbered.end()) return false;
    material = it->second.material;
    name = it->second.name;
    return true;
}

void WatchOverlays() {
    if (!g_init || g_overlay <= 0) return;
    for (int s = 0; s < 2; ++s) {
        fighters::Look look;
        if (!fighters::LookOf(s, look)) continue;
        std::vector<uintptr_t> components{look.body};
        for (const fighters::Look::Part& p : look.parts) components.push_back(p.component);
        for (const fighters::Look::Part& p : look.rigid) components.push_back(p.component);
        for (uintptr_t c : components) {
            if (!c || !ue::IsLiveObject(c)) continue;
            const uintptr_t m = RdOr<uintptr_t>(c + g_overlay, 0);
            uintptr_t& last = g_lastOverlay[c];
            if (m == last) continue;
            last = m;
            Log("OVERLAY P%d %s = %s", s + 1, ue::ObjName(c).c_str(), m ? Describe(m).c_str() : "none");
            if (m && g_overlays.insert(m).second) g_inventoryWanted = true;
        }
    }
    if (g_inventoryWanted) {  // what the effect loaded with it
        g_inventoryWanted = false;
        std::string r;
        LogInventory(r);
        Log("MATERIALS_INVENTORY %s (after a new overlay)", r.c_str());
    }
}

}  // namespace zanzo::materials
