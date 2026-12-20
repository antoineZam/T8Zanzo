#include "needs.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "log.h"
#include "mem.h"
#include "ue.h"

namespace zanzo::needs {

// One entry per line: tools/check_names.py reads them as they are written here.
const std::vector<Need>& All() {
    static const std::vector<Need> kNeeds = {
        // J1: a host actor and a pool of posed meshes
        {"/Script/Engine.Actor", "J1", false, "class of the ghosts' host actor", nullptr},
        {"/Script/Engine.SkeletalMeshActor", "J1", true, "host actor if a plain Actor cannot be spawned (REN-1)",
         nullptr},
        {"/Script/Engine.GameplayStatics", "J1", false, "static library: spawning the host actor", nullptr},
        {"/Script/Engine.GameplayStatics:BeginDeferredActorSpawnFromClass", "J1", false, "spawn the host actor",
         nullptr},
        {"/Script/Engine.GameplayStatics:FinishSpawningActor", "J1", false, "finish spawning the host actor", nullptr},
        {"/Script/Engine.Actor:AddComponentByClass", "J1", false, "add the ghosts' mesh components", nullptr},
        {"/Script/Engine.Actor:FinishAddComponent", "J1", true, "finish a deferred component", nullptr},
        {"/Script/Engine.Actor:K2_DestroyActor", "J1", false, "destroy the host when the match ends", nullptr},
        {"/Script/Engine.ActorComponent:K2_DestroyComponent", "J1", true, "destroy one ghost component", nullptr},
        {"/Script/Engine.PoseableMeshComponent", "J1", false, "class of a ghost: a mesh posed bone by bone", nullptr},
        {"/Script/Engine.PoseableMeshComponent:CopyPoseFromSkeletalComponent", "J1", false, "freeze the fighter's pose",
         nullptr},
        {"/Script/Engine.SkinnedMeshComponent:SetSkinnedAssetAndUpdate", "J1", false, "give a ghost the fighter's mesh",
         "/Script/Engine.SkinnedMeshComponent:SetSkeletalMesh"},
        {"/Script/Engine.SkinnedMeshComponent:SetSkeletalMesh", "J1", true, "the same, engine 5.0 name", nullptr},
        {"/Script/Engine.SkinnedMeshComponent:GetSkinnedAsset", "J1", false, "read the fighter's mesh",
         "/Script/Engine.SkinnedMeshComponent@SkinnedAsset"},
        {"/Script/Engine.SkinnedMeshComponent@SkinnedAsset", "J1", true, "the same, read as a property", nullptr},
        {"/Script/Engine.SkinnedMeshComponent:SetLeaderPoseComponent", "J1", false,
         "costume parts follow the ghost's pose", "/Script/Engine.SkinnedMeshComponent:SetMasterPoseComponent"},
        {"/Script/Engine.SkinnedMeshComponent:SetMasterPoseComponent", "J1", true, "the same, engine 5.0 name",
         nullptr},
        {"/Script/Engine.SceneComponent:K2_GetComponentToWorld", "J1", false, "where the fighter's mesh is", nullptr},
        {"/Script/Engine.SceneComponent:K2_SetWorldTransform", "J1", false, "put a ghost there", nullptr},
        {"/Script/Engine.SceneComponent:SetVisibility", "J1", false, "show / hide a ghost", nullptr},
        {"/Script/Engine.SceneComponent:SetHiddenInGame", "J1", true, "show / hide a ghost (other flag)", nullptr},
        {"/Script/Engine.Actor:SetActorHiddenInGame", "J1", true, "hide every ghost at once", nullptr},
        {"/Script/Engine.PrimitiveComponent:SetCastShadow", "J1", false, "ghosts cast no shadow", nullptr},
        {"/Script/Engine.PrimitiveComponent:SetCollisionEnabled", "J1", false, "ghosts collide with nothing", nullptr},
        {"/Script/Polaris.PolarisMasterSkeletalMeshComponent", "J1", false, "class of the fighter's MasterMesh",
         nullptr},
        // J1: the customisation's colours on the copies (seen in game: a copy with the meshes' own materials)
        {"/Script/Engine.PrimitiveComponent:GetMaterial", "J1", false, "the material the fighter shows in a slot",
         nullptr},
        {"/Script/Engine.MeshComponent@OverrideMaterials", "J1", true, "materials set on a component (for the log)",
         nullptr},
        {"/Script/Engine.PrimitiveComponent@CustomPrimitiveData", "J1", true, "per-component data: the defaults",
         nullptr},
        {"/Script/Engine.PrimitiveComponent@CustomPrimitiveDataInternal", "J1", true,
         "per-component data in use (the colours, as far as seen in game)", nullptr},
        {"/Script/Engine.PrimitiveComponent:SetCustomPrimitiveDataFloat", "J1", false,
         "the copy's per-component data, float by float", nullptr},
        {"/Script/Engine.PrimitiveComponent:SetDefaultCustomPrimitiveDataFloat", "J1", true,
         "the copy's per-component defaults", nullptr},
        // J1, method B if the pose copy gives nothing: the ghost posed bone by bone from the fighter's bones
        {"/Script/Engine.SceneComponent:GetSocketTransform", "J1", true,
         "method B: one of the fighter's bones, by name", nullptr},
        {"/Script/Engine.SkinnedMeshComponent:GetNumBones", "J1", true, "method B: how many bones to copy", nullptr},
        {"/Script/Engine.SkinnedMeshComponent:GetBoneName", "J1", true, "method B: the name of each bone", nullptr},
        {"/Script/Engine.PoseableMeshComponent:SetBoneTransformByName", "J1", true,
         "method B: pose one bone of the ghost", nullptr},
        // J1, what a fighter is made of (fighters::ScanComponents logs it): pose leaders, animation, attached pieces
        {"/Script/Engine.SkinnedMeshComponent@LeaderPoseComponent", "J1", true,
         "the mesh a costume part takes its pose from", "/Script/Engine.SkinnedMeshComponent@MasterPoseComponent"},
        {"/Script/Engine.SkinnedMeshComponent@MasterPoseComponent", "J1", true, "the same, engine 5.0 name", nullptr},
        {"/Script/Engine.SkeletalMeshComponent@AnimationMode", "J1", true, "how the MasterMesh is animated", nullptr},
        {"/Script/Engine.SkeletalMeshComponent@AnimScriptInstance", "J1", true,
         "the MasterMesh's animation instance, if any", nullptr},
        {"/Script/Engine.SceneComponent@AttachParent", "J1", true, "pieces of other actors hanging from the fighter",
         nullptr},
        {"/Script/Polaris.PolarisItemBaseActor", "J1", true, "class of a customisation item (hat, weapon...)", nullptr},
        {"/Script/Engine.StaticMeshComponent", "J1", true, "rigid pieces of a costume or an item", nullptr},
        {"/Script/Engine.StaticMeshComponent@StaticMesh", "J1", true, "the mesh of a rigid piece", nullptr},
        {"/Script/Engine.StaticMeshComponent:SetStaticMesh", "J1", true, "copy a rigid piece into the ghost", nullptr},
        {"/Script/Engine.SceneComponent:K2_AttachToComponent", "J1", true, "attach a ghost's parts to its leader",
         nullptr},
        {"/Script/Engine.SceneComponent:IsVisible", "J1", true, "copy only the parts that are drawn", nullptr},
        {"/Script/Engine.PrimitiveComponent:SetBoundsScale", "J1", true,
         "a frozen ghost not culled when the camera is close", nullptr},
        {"/Script/Niagara.NiagaraFunctionLibrary:OverrideSystemUserVariableSkeletalMeshComponent", "J1", true,
         "option D: a game effect that samples the fighter's mesh", nullptr},
        // J2: the ghost material
        {"/Script/Engine.Material", "J2", false, "materials of the game (inventory)", nullptr},
        {"/Script/Engine.MaterialInstanceConstant", "J2", false, "material instances of the game (inventory)", nullptr},
        {"/Script/Engine.MaterialInstanceDynamic", "J2", false, "the ghost's own material", nullptr},
        {"/Script/Engine.PrimitiveComponent:GetNumMaterials", "J2", false, "how many materials a ghost part has",
         nullptr},
        {"/Script/Engine.PrimitiveComponent:SetMaterial", "J2", false, "put the ghost material on a part", nullptr},
        {"/Script/Engine.KismetMaterialLibrary:CreateDynamicMaterialInstance", "J2", false,
         "a dynamic material from a material of the game",
         "/Script/Engine.PrimitiveComponent:CreateDynamicMaterialInstance"},
        {"/Script/Engine.PrimitiveComponent:CreateDynamicMaterialInstance", "J2", true, "the same, on a component",
         nullptr},
        {"/Script/Engine.MaterialInstanceDynamic:SetVectorParameterValue", "J2", false, "colour of the ghost", nullptr},
        {"/Script/Engine.MaterialInstanceDynamic:SetScalarParameterValue", "J2", false, "opacity, fade", nullptr},
        {"/Script/Engine.MeshComponent:SetScalarParameterValueOnMaterials", "J2", true, "fade every part at once",
         nullptr},
        {"/Script/Engine.MeshComponent:SetVectorParameterValueOnMaterials", "J2", true, "colour every part at once",
         nullptr},
        {"/Script/Engine.MeshComponent:SetOverlayMaterial", "J2", true, "overlay material (engine 5.1 and later)",
         nullptr},
        {"/Script/Engine.MeshComponent@OverlayMaterial", "J2", true, "overlay material the game sets (Heat, Rage)",
         nullptr},
        {"/Script/Engine.PrimitiveComponent:SetTranslucentSortPriority", "J2", true, "draw order of the ghosts",
         nullptr},
        {"/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking", "J2", true,
         "load a ghost base by path in every match (ghost_base_path)", nullptr},
        // J2, black mist (M0 to M2): a base loaded by path, the textures a base reads, the mist's PNG put on it
        {"/Script/Engine.KismetSystemLibrary:MakeSoftObjectPath", "J2", true, "ghost_base_path: a path made from text",
         nullptr},
        {"/Script/Engine.KismetSystemLibrary:Conv_SoftObjPathToSoftObjRef", "J2", true,
         "ghost_base_path: the path as LoadAsset_Blocking takes it", nullptr},
        {"/Script/Engine.MaterialInstance@TextureParameterValues", "J2", true,
         "the textures a base binds (SKEL_PARAMS, GHOST_PARAMS)", nullptr},
        {"/Script/Engine.TextureParameterValue@ParameterValue", "J2", true, "the texture of one texture parameter",
         nullptr},
        {"/Script/Engine.Texture2D@ImportedSize", "J2", true, "a bound texture's size, for the log", nullptr},
        {"/Script/Engine.Texture@CompressionSettings", "J2", true, "a bound texture's kind (mask, grayscale...)",
         nullptr},
        {"/Script/Engine.KismetRenderingLibrary", "J2", true,
         "black mist M2: the library ImportFileAsTexture2D is called on", nullptr},
        {"/Script/Engine.KismetRenderingLibrary:ImportFileAsTexture2D", "J2", true,
         "black mist M2: the mist's PNG from disk, as a texture", nullptr},
        {"/Script/Engine.Texture2D", "J2", true, "black mist M2: the class of an imported image (GHOST_TEXTURE)",
         nullptr},
        {"/Script/Engine.MaterialInstanceDynamic:SetTextureParameterValue", "J2", true,
         "black mist M2: the mist on the ghost material", nullptr},
        // J3-J4: positions, sound, particle fallback
        {"/Script/Engine.Actor@RootComponent", "J3", false, "the fighter's root component", nullptr},
        {"/Script/Engine.SceneComponent@RelativeLocation", "J3", false, "fighter position",
         "/Script/Engine.Actor:K2_GetActorLocation"},
        {"/Script/Engine.SceneComponent@RelativeRotation", "J3", false, "fighter facing",
         "/Script/Engine.Actor:K2_GetActorRotation"},
        {"/Script/Engine.Actor:K2_GetActorLocation", "J3", true, "fighter position, by a call", nullptr},
        {"/Script/Engine.Actor:K2_GetActorRotation", "J3", true, "fighter facing, by a call", nullptr},
        {"/Script/AkAudio.AkGameplayStatics:PostEventByName", "J4", false, "the evade sound", nullptr},
        {"/Script/Niagara.NiagaraFunctionLibrary:SpawnSystemAtLocation", "J4", true,
         "particles if no ghost can be drawn", nullptr},
    };
    return kNeeds;
}

namespace {

struct Split {
    std::string object;    // the class or function path FindObjects takes
    std::string property;  // after '@', else empty
};
Split SplitPath(const char* path) {
    std::string p(path);
    size_t at = p.find('@');
    if (at == std::string::npos) return {p, ""};
    return {p.substr(0, at), p.substr(at + 1)};
}

std::string Describe(uintptr_t fn) {
    uint32_t flags = RdOr<uint32_t>(fn + ue::kFuncFlags, 0);
    uint16_t size = RdOr<uint16_t>(fn + ue::kFuncParmsSize, 0);
    char b[80];
    snprintf(b, sizeof b, " (%s, %u bytes of parameters):", flags & ue::FUNC_Native ? "native" : "script", size);
    std::string out = b;
    std::vector<ue::Param> params = ue::Params(fn);
    for (const ue::Param& p : params) {
        snprintf(b, sizeof b, " %s %s @%#x %d;", p.name.c_str(), p.type.c_str(), p.offset, p.size);
        out += b;
    }
    if (params.empty()) out += " none";
    return out;
}

}  // namespace

bool LogInventory(std::string& summary) {
    const std::vector<Need>& all = All();
    std::vector<Split> split;
    std::vector<std::string> paths;
    split.reserve(all.size());
    paths.reserve(all.size());
    for (const Need& n : all) {
        split.push_back(SplitPath(n.path));
        paths.push_back(split.back().object);
    }
    const std::vector<uintptr_t> objs = ue::FindObjects(paths);
    // A class or a function is there when its object is; a property, when its class declares it (its offset).
    std::vector<int> offset(all.size(), -1);
    std::vector<bool> found(all.size());
    for (size_t i = 0; i < all.size(); ++i) {
        if (objs[i] && !split[i].property.empty()) offset[i] = ue::ParamOffset(objs[i], split[i].property.c_str());
        found[i] = objs[i] && (split[i].property.empty() || offset[i] >= 0);
    }
    auto there = [&](const char* path) {
        auto it = std::find_if(all.begin(), all.end(), [&](const Need& n) { return strcmp(n.path, path) == 0; });
        return it != all.end() && found[static_cast<size_t>(it - all.begin())];
    };
    size_t ok = 0;
    bool usable = true;
    std::string missing;
    for (size_t i = 0; i < all.size(); ++i) {
        const Need& n = all[i];
        std::string detail;
        if (found[i]) {
            ++ok;
            if (!split[i].property.empty())
                detail = " at " + std::to_string(offset[i]);
            else if (split[i].object.find(':') != std::string::npos)
                detail = Describe(objs[i]);
        } else {
            bool altOk = n.alt && there(n.alt);
            usable = usable && (n.optional || altOk);
            missing += std::string(missing.empty() ? " " : ", ") + n.path;
            if (n.alt)
                detail = std::string(" -> alternative ") + n.alt + (altOk ? " there" : " MISSING too");
            else
                detail = n.optional ? " (optional)" : " (REQUIRED)";
        }
        Log("UNREAL %-7s %s %s%s | %s", found[i] ? "ok" : "MISSING", n.milestone, n.path, detail.c_str(), n.use);
    }
    char b[120];
    snprintf(b, sizeof b, "%zu/%zu found, %s", ok, all.size(),
             usable ? "every required one or its alternative there" : "A REQUIRED ONE IS MISSING");
    summary = b + (missing.empty() ? std::string() : " | missing:" + missing);
    return usable;
}

}  // namespace zanzo::needs
