#include "materials.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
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
// MaterialInstance: its parent and its parameter arrays (TArray: pointer, then Num). Atomic: the game thread reads
// them too (InstanceInfo), Init writes them on the watch thread.
std::atomic<int> g_parent{-1}, g_scalars{-1}, g_vectors{-1}, g_textures{-1};
int g_scalarStride = 0, g_vectorStride = 0;    // sizes of ScalarParameterValue, VectorParameterValue
int g_textureStride = 0, g_textureValue = -1;  // TextureParameterValue: its size, its ParameterValue (the texture)
uintptr_t g_texture2DClass = 0;                // Texture2D
int g_importedSize = -1, g_compression = -1;   // Texture2D.ImportedSize (FIntPoint), Texture.CompressionSettings
int g_overlay = -1;                            // MeshComponent.OverlayMaterial
std::map<uintptr_t, int> g_bases;              // translucent base materials logged, with their number
std::set<uintptr_t> g_instances;               // instances looked at
std::set<uintptr_t> g_overlays;                // overlay materials seen
std::map<uintptr_t, uintptr_t> g_lastOverlay;  // component -> its overlay material last logged
bool g_inventoryWanted = false;                // a new overlay: inventory again at the next tick
constexpr size_t kMaxLines = 1500;             // MAT_ lines per inventory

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

// Materials on animated meshes (the J2 trials showed the game's effect materials are not built for them). Watch
// thread only.
uintptr_t g_skinnedClass = 0, g_skeletalMeshClass = 0;
int g_componentAsset = -1, g_overrides = -1, g_meshMaterials = -1, g_skeletalMaterialStride = 0;
std::set<uintptr_t> g_skinnedBases;      // bases logged as drawn on an animated mesh
std::set<uintptr_t> g_paramsLogged;      // instances whose parameter names were logged
std::set<uintptr_t> g_midParentsLogged;  // parents of which one MID's parameter names were logged
uintptr_t g_lookActor[2] = {};           // the fighter whose materials' parameters were last logged, per side

bool Init() {
    if (g_init) return true;
    const std::vector<uintptr_t> f = ue::FindObjects(
        {"/Script/Engine.Material", "/Script/Engine.MaterialInstance", "/Script/Engine.ScalarParameterValue",
         "/Script/Engine.VectorParameterValue", "/Script/Engine.MeshComponent", "/Script/Engine.SkinnedMeshComponent",
         "/Script/Engine.SkeletalMesh", "/Script/Engine.SkeletalMaterial", "/Script/Engine.TextureParameterValue",
         "/Script/Engine.Texture2D", "/Script/Engine.Texture"});
    if (!f[0] || !f[1]) return false;
    g_skinnedClass = f[5];
    g_skeletalMeshClass = f[6];
    g_componentAsset = f[5] ? ue::ParamOffset(f[5], "SkinnedAsset") : -1;
    g_overrides = f[4] ? ue::ParamOffset(f[4], "OverrideMaterials") : -1;
    g_meshMaterials = f[6] ? ue::ParamOffset(f[6], "Materials") : -1;
    g_skeletalMaterialStride = f[7] ? RdOr<int32_t>(f[7] + ue::kStructSize, 0) : 0;
    if (g_skeletalMaterialStride < 8 || g_skeletalMaterialStride > 256) g_skeletalMaterialStride = 0;
    g_materialClass = f[0];
    g_instanceClass = f[1];
    g_blendMode = ue::ParamOffset(f[0], "BlendMode");
    g_domain = ue::ParamOffset(f[0], "MaterialDomain");
    g_shadingModel = ue::ParamOffset(f[0], "ShadingModel");
    g_parent = ue::ParamOffset(f[1], "Parent");
    g_scalars = ue::ParamOffset(f[1], "ScalarParameterValues");
    g_vectors = ue::ParamOffset(f[1], "VectorParameterValues");
    g_textures = ue::ParamOffset(f[1], "TextureParameterValues");
    auto stride = [](uintptr_t s) {
        const int n = s ? RdOr<int32_t>(s + ue::kStructSize, 0) : 0;
        return n >= 8 && n <= 256 ? n : 0;
    };
    g_scalarStride = stride(f[2]);
    g_vectorStride = stride(f[3]);
    g_textureStride = stride(f[8]);
    g_textureValue = f[8] ? ue::ParamOffset(f[8], "ParameterValue") : -1;
    g_texture2DClass = f[9];
    g_importedSize = f[9] ? ue::ParamOffset(f[9], "ImportedSize") : -1;
    g_compression = f[10] ? ue::ParamOffset(f[10], "CompressionSettings") : -1;
    g_overlay = f[4] ? ue::ParamOffset(f[4], "OverlayMaterial") : -1;
    g_init = g_blendMode > 0 && g_parent > 0;
    return g_init;
}

uint8_t Blend(uintptr_t material) { return RdOr<uint8_t>(material + g_blendMode, 255); }

// A material instance's parent (0: none, or not known).
uintptr_t ParentOf(uintptr_t mi) {
    const int at = g_parent.load(std::memory_order_relaxed);
    return at > 0 ? RdOr<uintptr_t>(mi + at, 0) : 0;
}

// The base material under a material (itself if it is one), following the instances' parents.
uintptr_t BaseOf(uintptr_t m) {
    for (int depth = 0; Plausible(m) && depth < 8; ++depth) {
        if (ue::IsA(m, g_materialClass)) return m;
        m = ParentOf(m);
    }
    return 0;
}

// "Opacity, Color, ...": the parameter names in an instance's scalar or vector values (the name leads each entry), the
// first `most` of them.
std::string Names(uintptr_t mi, int offset, int stride, int32_t most = 48) {
    if (offset <= 0 || stride <= 0) return "?";
    const uintptr_t data = RdOr<uintptr_t>(mi + offset, 0);
    const int32_t n = RdOr<int32_t>(mi + offset + 8, 0);
    if (n <= 0 || !Plausible(data)) return "";
    std::string out;
    for (int32_t i = 0; i < n && i < most; ++i) {
        uint32_t name[2];
        std::string s;
        if (!SafeCopy(name, data + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(stride), sizeof name) ||
            !ue::NameOf(name[0], name[1], s))
            s = "?";
        out += (i ? ", " : "") + s;
    }
    if (n > most) out += ", ...";
    return out;
}

// "BaseTex = T_x (Texture2D 512x512, compression 0), MaskTex = none": the texture parameters an instance sets (black
// mist, M0: which texture a base reads, to put the mist there), each with the texture bound, its class, its size as
// imported (Texture2D.ImportedSize, kept in a cooked game) and its compression (TextureCompressionSettings: 0 default,
// 2 masks, 3 grayscale, 7 alpha...); "?" if the layout is not known.
std::string Textures(uintptr_t mi) {
    const int at = g_textures.load(std::memory_order_relaxed);
    if (at <= 0 || g_textureStride <= 0 || g_textureValue < 0 || g_textureValue + 8 > g_textureStride) return "?";
    const uintptr_t data = RdOr<uintptr_t>(mi + at, 0);
    const int32_t n = RdOr<int32_t>(mi + at + 8, 0);
    if (n <= 0 || !Plausible(data)) return "";
    std::string out;
    for (int32_t i = 0; i < n && i < 64; ++i) {
        const uintptr_t entry = data + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(g_textureStride);
        uint32_t name[2];
        std::string s;
        if (!SafeCopy(name, entry, sizeof name) || !ue::NameOf(name[0], name[1], s)) s = "?";
        const uintptr_t t = RdOr<uintptr_t>(entry + g_textureValue, 0);
        s += " = ";
        if (!Plausible(t) || !ue::IsLiveObject(t)) {
            s += t ? "?" : "none";
        } else {
            s += ue::ObjName(t) + " (" + ue::ClassName(t);
            if (g_texture2DClass && g_importedSize > 0 && ue::IsA(t, g_texture2DClass)) {
                int32_t size[2] = {};
                if (SafeCopy(size, t + g_importedSize, sizeof size))
                    s += " " + std::to_string(size[0]) + "x" + std::to_string(size[1]);
            }
            if (g_compression > 0) s += ", compression " + std::to_string(RdOr<uint8_t>(t + g_compression, 255));
            s += ")";
        }
        out += (i ? ", " : "") + s;
    }
    if (n > 64) out += ", ...";
    return out;
}

// The path of an asset of the game ("/Game/Folder/MI_x.MI_x", what ghost_base_path takes), "-" for an object made
// at run time (a MaterialInstanceDynamic: its outer is a component, not a package).
std::string AssetPath(uintptr_t m) {
    const uintptr_t outer = RdOr<uintptr_t>(m + ue::kObjOuter, 0);
    return Plausible(outer) && ue::ClassName(outer) == "Package" ? ue::PathName(m) : "-";
}

// The materials a mesh component draws, slot by slot: its override where it has one, else its skeletal mesh's own.
std::vector<uintptr_t> MaterialsOf(uintptr_t component) {
    std::vector<uintptr_t> out;
    const uintptr_t overrides = g_overrides > 0 ? RdOr<uintptr_t>(component + g_overrides, 0) : 0;
    const int32_t numOverrides = g_overrides > 0 ? RdOr<int32_t>(component + g_overrides + 8, 0) : 0;
    uintptr_t own = 0;
    int32_t numOwn = 0;
    const uintptr_t asset = g_componentAsset > 0 ? RdOr<uintptr_t>(component + g_componentAsset, 0) : 0;
    if (Plausible(asset) && g_skeletalMeshClass && ue::IsA(asset, g_skeletalMeshClass) && g_meshMaterials > 0 &&
        g_skeletalMaterialStride) {
        own = RdOr<uintptr_t>(asset + g_meshMaterials, 0);
        numOwn = RdOr<int32_t>(asset + g_meshMaterials + 8, 0);
    }
    const int32_t n = numOverrides > numOwn ? numOverrides : numOwn;
    for (int32_t i = 0; i < n && i < 64; ++i) {
        uintptr_t m = 0;
        if (i < numOverrides && Plausible(overrides)) m = RdOr<uintptr_t>(overrides + static_cast<uintptr_t>(i) * 8, 0);
        if (!m && i < numOwn && Plausible(own))
            m = RdOr<uintptr_t>(own + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(g_skeletalMaterialStride), 0);
        if (Plausible(m)) out.push_back(m);
    }
    return out;
}

// SKEL_PARAMS: every parameter name of the material instances a fighter draws (its MIDs and what they are made
// from), once per instance; a MID only once per parent, as the fighter has dozens on the same one. To find a fade
// (dither, opacity) and a glow among the costume's own materials, which are built for animated meshes.
void LogFighterParams(int s, const fighters::Look& look) {
    std::vector<uintptr_t> components{look.body};
    for (const fighters::Look::Part& p : look.parts) components.push_back(p.component);
    for (const fighters::Look::Part& p : look.rigid) components.push_back(p.component);
    char prefix[32];
    snprintf(prefix, sizeof prefix, "SKEL_PARAMS P%d ", s + 1);
    for (uintptr_t c : components) {
        if (!ue::IsLiveObject(c)) continue;
        for (uintptr_t m : MaterialsOf(c)) {
            for (int depth = 0; Plausible(m) && depth < 8 && !ue::IsA(m, g_materialClass); ++depth) {
                const uintptr_t parent = ParentOf(m);
                const bool dynamic = ue::ClassName(m) == "MaterialInstanceDynamic";
                if (dynamic ? g_midParentsLogged.insert(parent).second : g_paramsLogged.insert(m).second)
                    LogLong(prefix, ue::ObjName(c) + ": " + ue::ObjName(m) + " (" + ue::ClassName(m) + ") < " +
                                        (Plausible(parent) ? ue::ObjName(parent) : "-") + " | scalars [" +
                                        Names(m, g_scalars, g_scalarStride, 256) + "] | vectors [" +
                                        Names(m, g_vectors, g_vectorStride, 256) + "] | textures [" + Textures(m) +
                                        "] | path " + (dynamic ? "-" : AssetPath(m)) +
                                        (Plausible(parent) && ue::IsA(parent, g_materialClass)
                                             ? " | base path " + AssetPath(parent)
                                             : ""));
                m = parent;
            }
        }
    }
}

// The bases of animated meshes worth a SKEL_CANDIDATE line: translucent, additive and the like (not opaque, not
// masked), and those whose name says a trail, a fade (Disappear...) or the "PHK" family, whatever their blend.
constexpr size_t kCandidateInstances = 4, kMaxCandidateLines = 48;
bool IsGhostCandidate(const std::string& name, uint8_t blend) {
    if (blend >= 2) return true;
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* word : {"trail", "phk", "disap", "fade", "ghost", "shadow", "smoke", "mist"})
        if (lower.find(word) != std::string::npos) return true;
    return false;
}

// "MI_x (MaterialInstanceConstant) < MI_y < M_z, Translucent": a material and what it is made from.
std::string Describe(uintptr_t m) {
    std::string out = ue::ObjName(m) + " (" + ue::ClassName(m) + ")";
    uintptr_t p = m;
    for (int depth = 0; depth < 8 && !ue::IsA(p, g_materialClass); ++depth) {
        p = ParentOf(p);
        if (!Plausible(p)) break;
        out += " < " + ue::ObjName(p);
    }
    const uintptr_t base = BaseOf(m);
    out += std::string(", ") + (base ? BlendName(Blend(base)) : "no base");
    if (auto it = g_bases.find(base); it != g_bases.end()) out += ", base #" + std::to_string(it->second);
    return out;
}

}  // namespace

size_t NewMatch() {
    // The objects gone since (a level's MIDs and components): a set of them would only grow over a session, and miss
    // a new object made where one of them was. Those still loaded stay, so nothing is logged or numbered again.
    auto gone = [](uintptr_t a) { return !ue::IsLiveObject(a); };
    size_t n = std::erase_if(g_instances, gone) + std::erase_if(g_overlays, gone) +
               std::erase_if(g_skinnedBases, gone) + std::erase_if(g_paramsLogged, gone) +
               std::erase_if(g_midParentsLogged, gone);
    n += std::erase_if(g_bases, [&](const auto& kv) { return gone(kv.first); });
    n += std::erase_if(g_lastOverlay, [&](const auto& kv) { return gone(kv.first); });
    return n;
}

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

std::string InstanceInfo(uintptr_t m) {
    std::string parents;
    uintptr_t p = m;
    for (int depth = 0; depth < 8; ++depth) {
        p = ParentOf(p);
        if (!Plausible(p)) break;
        parents += (depth ? " < " : "") + ue::ObjName(p);
    }
    auto count = [m](const std::atomic<int>& offset) {
        const int at = offset.load(std::memory_order_relaxed);
        return at > 0 ? RdOr<int32_t>(m + at + 8, -1) : -1;
    };
    char b[96];
    snprintf(b, sizeof b, ", scalars %d, vectors %d, textures %d)", count(g_scalars), count(g_vectors),
             count(g_textures));
    return " (parent " + (parents.empty() ? std::string("-") : parents) + b;
}

std::string Details(uintptr_t m) {
    if (!Init() || !Plausible(m)) return "?";
    std::string out = "path " + AssetPath(m);
    uintptr_t p = m;
    for (int depth = 0; Plausible(p) && depth < 8; ++depth) {
        out += std::string(depth ? " < " : "; ") + ue::ObjName(p) + " (" + ue::ClassName(p);
        if (ue::IsA(p, g_materialClass)) {
            out += std::string(", ") + BlendName(Blend(p)) + ")";
            break;
        }
        out += ": scalars [" + Names(p, g_scalars, g_scalarStride, 256) + "] vectors [" +
               Names(p, g_vectors, g_vectorStride, 256) + "] textures [" + Textures(p) + "])";
        p = ParentOf(p);
    }
    return out;
}

std::vector<std::pair<std::string, ue::FName>> TextureParams(uintptr_t m) {
    std::vector<std::pair<std::string, ue::FName>> out;
    const int at = g_textures.load(std::memory_order_relaxed);
    if (!Init() || at <= 0 || g_textureStride < 8) return out;
    uintptr_t p = m;
    for (int depth = 0; Plausible(p) && depth < 8 && !ue::IsA(p, g_materialClass); ++depth, p = ParentOf(p)) {
        const uintptr_t data = RdOr<uintptr_t>(p + at, 0);
        const int32_t n = RdOr<int32_t>(p + at + 8, 0);
        if (n <= 0 || !Plausible(data)) continue;
        for (int32_t i = 0; i < n && i < 64; ++i) {
            uint32_t name[2];
            std::string text;
            if (!SafeCopy(name, data + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(g_textureStride),
                          sizeof name) ||
                !ue::NameOf(name[0], name[1], text) || text.empty() || text == "None")
                continue;
            const bool seen = std::any_of(out.begin(), out.end(), [&](const auto& e) { return e.first == text; });
            if (!seen) out.emplace_back(text, ue::FName{name[0], name[1]});
        }
    }
    return out;
}

bool Named(const char* name, uintptr_t& material, int& number) {
    std::lock_guard<std::mutex> lock(g_mu);
    for (const auto& [n, entry] : g_numbered)
        if (entry.name == name) {
            material = entry.material;
            number = n;
            return true;
        }
    return false;
}

uintptr_t Find(const std::string& name, int& number) {
    uintptr_t found = 0;
    if (Named(name.c_str(), found, number) && ue::IsLiveObject(found)) return found;
    number = 0;
    found = 0;
    if (!Init()) return 0;
    ue::ForEachObject([&](uintptr_t o) {
        if ((ue::IsA(o, g_materialClass) || ue::IsA(o, g_instanceClass)) && ue::ObjName(o) == name) found = o;
        return found == 0;
    });
    return found;
}

bool Candidate(int n, uintptr_t& material, std::string& name) {
    std::lock_guard<std::mutex> lock(g_mu);
    auto it = g_numbered.find(n);
    if (it == g_numbered.end()) return false;
    material = it->second.material;
    name = it->second.name;
    return true;
}

void LogSkinnedMaterials(std::string& report) {
    if (!Init() || !g_skinnedClass) {
        report = "the material or mesh classes or their properties were not found";
        return;
    }
    struct Use {
        int slots = 0;
        std::string example;
        std::vector<std::pair<uintptr_t, std::string>> instances;  // the first few drawn from it, and where
    };
    std::map<uintptr_t, Use> uses;  // base material -> where it is drawn
    ue::ForEachObject([&](uintptr_t o) {
        if (!ue::IsA(o, g_skinnedClass)) return;
        const std::string name = ue::ObjName(o);
        const uintptr_t owner = RdOr<uintptr_t>(o + ue::kObjOuter, 0);
        if (name.starts_with("Default__") || (Plausible(owner) && ue::ClassName(owner) == "Actor"))
            return;  // a class default, or one of Zanzo's copies (their host is a plain Actor)
        for (uintptr_t m : MaterialsOf(o)) {
            const uintptr_t base = BaseOf(m);
            if (!base) continue;
            Use& u = uses[base];
            const std::string where = name + " of " + (Plausible(owner) ? ue::ObjName(owner) : "-");
            if (u.slots++ == 0) u.example = ue::ObjName(m) + " on " + where;
            const bool seen =
                std::any_of(u.instances.begin(), u.instances.end(), [m](const auto& i) { return i.first == m; });
            if (!seen && u.instances.size() < kCandidateInstances) u.instances.emplace_back(m, where);
        }
    });
    size_t logged = 0, seeThrough = 0, candidates = 0;
    for (const auto& [base, u] : uses) {
        const uint8_t blend = Blend(base);
        if (blend != 0) ++seeThrough;
        if (!g_skinnedBases.insert(base).second) continue;
        ++logged;
        Log("SKEL_BASE %s blend=%s slots=%d path %s e.g. %s", ue::ObjName(base).c_str(), BlendName(blend), u.slots,
            AssetPath(base).c_str(), u.example.c_str());
        // A ghost base to try (black mist): a see-through base, or a trail's or a fade's, with the instances drawn
        // from it, each with its path (what ghost_base_path takes) and its parameters down to the base. Once per base.
        if (!IsGhostCandidate(ue::ObjName(base), blend)) continue;
        for (const auto& [m, where] : u.instances)
            if (++candidates <= kMaxCandidateLines)
                LogLong("SKEL_CANDIDATE ", ue::ObjName(m) + " on " + where + " | " + Details(m));
    }
    if (candidates > kMaxCandidateLines)
        Log("SKEL_CANDIDATE %zu more not logged (at most %zu lines per match)", candidates - kMaxCandidateLines,
            kMaxCandidateLines);
    char b[160];
    snprintf(b, sizeof b, "%zu base material(s) drawn on animated meshes, %zu of them not opaque; %zu new", uses.size(),
             seeThrough, logged);
    report = b;
}

void WatchOverlays() {
    if (!g_init) return;
    for (int s = 0; s < 2; ++s) {
        fighters::Look look;
        if (!fighters::LookOf(s, look)) continue;
        if (look.body && look.actor != g_lookActor[s]) {  // a new fighter on this side: its materials' parameters
            g_lookActor[s] = look.actor;
            LogFighterParams(s, look);
        }
        if (g_overlay <= 0) continue;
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
