#include "assets.h"

#include <atomic>
#include <cstring>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "log.h"
#include "mem.h"
#include "settings.h"
#include "ticks.h"
#include "ue.h"

namespace zanzo::assets {

namespace {

// A function of the library, found by the watch thread with its parameters' layout.
struct Fn {
    const char* path;
    uintptr_t func = 0;
    ue::Layout layout;
    const char* Name() const { return strrchr(path, ':') + 1; }
};
Fn g_makePath{"/Script/Engine.KismetSystemLibrary:MakeSoftObjectPath"};
Fn g_toRef{"/Script/Engine.KismetSystemLibrary:Conv_SoftObjPathToSoftObjRef"};
Fn g_load{"/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"};
Fn* const kFns[] = {&g_makePath, &g_toRef, &g_load};

uintptr_t g_library = 0;  // Default__KismetSystemLibrary: the static functions are called on it
std::atomic<bool> g_ready{false};
std::atomic<uint32_t> g_loads{0};

// FString as a function takes it: its characters (with the terminating 0), their count with it, the room.
struct FString {
    const wchar_t* data;
    int32_t num, max;
};
static_assert(sizeof(FString) == 16);

// ---- game thread only ----------------------------------------------------------------------------------------
uint32_t g_match = 0;
std::string g_list;                                     // the ghost_base_path the last loads were for
bool g_listRead = false;                                // g_list holds one (an empty list is one too)
bool g_broken = false;                                  // a call faulted: no more loads in this session
std::vector<std::pair<std::string, uintptr_t>> g_kept;  // each path loaded and its object, kept loaded

bool Run(const Fn& fn, ue::Parms& p, std::string& why) {
    if (!p.Ok()) {
        why = std::string(fn.Name()) + ": " + p.Errors();
        return false;
    }
    if (Fault f; !ue::Call(g_library, fn.func, p.Data(), &f)) {
        why = std::string(fn.Name()) + (f.code ? ": the call faulted: " + Describe(f) : ": nothing to call");
        g_broken = g_broken || f.code != 0;
        return false;
    }
    return true;
}

// The object at `path` ("/Game/Folder/MI_x.MI_x", ASCII: settings::ObjectPaths), loaded if it is not; 0 with the
// reason in `why` if there is none.
uintptr_t Load(const std::string& path, std::string& why) {
    const std::wstring text(path.begin(), path.end());
    const int32_t chars = static_cast<int32_t>(text.size() + 1);
    const FString string{text.c_str(), chars, chars};
    ue::Parms make(g_makePath.layout);
    make.Set("PathString", string, "StrProperty");
    if (!Run(g_makePath, make, why)) return 0;
    ue::Parms ref(g_toRef.layout);
    ref.CopyFrom("SoftObjectPath", make, "ReturnValue", "StructProperty");
    if (!Run(g_toRef, ref, why)) return 0;
    ue::Parms load(g_load.layout);
    load.CopyFrom("Asset", ref, "ReturnValue", "SoftObjectProperty");
    if (!Run(g_load, load, why)) return 0;
    uintptr_t obj = 0;
    if (!load.Get("ReturnValue", obj) || !obj) {
        why = "no such asset (LoadAsset_Blocking gave none)";
        return 0;
    }
    return obj;
}

bool Kept(const std::string& path) {
    for (const auto& [p, obj] : g_kept)
        if (p == path && ue::IsLiveObject(obj)) return true;
    return false;
}

}  // namespace

bool Init(std::string& report) {
    std::vector<std::string> paths = {"/Script/Engine.Default__KismetSystemLibrary"};
    for (const Fn* fn : kFns) paths.emplace_back(fn->path);
    const std::vector<uintptr_t> found = ue::FindObjects(paths);
    std::string missing, unfit;
    for (size_t i = 0; i < paths.size(); ++i)
        if (!found[i]) missing += " " + paths[i];
    if (!missing.empty()) {
        report = "missing:" + missing + " (ghost_base_path loads nothing)";
        return false;
    }
    g_library = found[0];
    for (size_t i = 0; i < std::size(kFns); ++i) {
        kFns[i]->func = found[i + 1];
        kFns[i]->layout = ue::Layout::For(found[i + 1]);
        if (!kFns[i]->layout.Ok()) unfit += std::string(" ") + kFns[i]->Name() + " (" + kFns[i]->layout.Error() + ")";
    }
    // The parameters Load gives, by name and type: a size reflection says (FSoftObjectPath is 24 or 32 bytes,
    // depending on the engine), so a struct is copied whole from one call's return value to the next call.
    const struct {
        const Fn* fn;
        const char* name;
        const char* type;
    } kParams[] = {{&g_makePath, "PathString", "StrProperty"},     {&g_makePath, "ReturnValue", "StructProperty"},
                   {&g_toRef, "SoftObjectPath", "StructProperty"}, {&g_toRef, "ReturnValue", "SoftObjectProperty"},
                   {&g_load, "Asset", "SoftObjectProperty"},       {&g_load, "ReturnValue", "ObjectProperty"}};
    for (const auto& k : kParams) {
        const ue::Param* p = k.fn->layout.Find(k.name);
        if (!p || p->type != k.type)
            unfit += std::string(" ") + k.fn->Name() + "." + k.name + " (" + (p ? p->type : "missing") + ", not " +
                     k.type + ")";
    }
    const ue::Param* made = g_makePath.layout.Find("ReturnValue");
    const ue::Param* taken = g_toRef.layout.Find("SoftObjectPath");
    if (made && taken && made->size != taken->size)
        unfit += " FSoftObjectPath (" + std::to_string(made->size) + " bytes made, " + std::to_string(taken->size) +
                 " taken)";
    if (!unfit.empty()) {
        report = "parameters not as expected:" + unfit + " (ghost_base_path loads nothing)";
        return false;
    }
    report = "MakeSoftObjectPath, Conv_SoftObjPathToSoftObjRef, LoadAsset_Blocking found (a soft object path of " +
             std::to_string(made ? made->size : 0) + " bytes)";
    g_ready.store(true, std::memory_order_release);
    return true;
}

void Pass(uint32_t match) {
    if (!g_ready.load(std::memory_order_acquire) || g_broken) return;
    const settings::Settings& st = settings::Current();
    if (match == g_match && g_listRead && st.ghostBasePath == g_list) return;
    g_match = match;
    g_list = st.ghostBasePath;
    g_listRead = true;
    std::vector<std::string> skipped;
    const std::vector<std::string> paths = settings::ObjectPaths(st.ghostBasePath, skipped);
    for (const std::string& item : skipped)
        Log("GHOST_LOADED '%s' skipped: not an object path such as /Game/Folder/MI_x.MI_x (Zanzo.log gives a loaded "
            "base's: GHOST_PARAMS 'path', SKEL_PARAMS)",
            item.c_str());
    bool loaded = false;
    for (const std::string& path : paths) {
        if (Kept(path)) continue;  // loaded in an earlier match, still there
        std::string why;
        const uint64_t start = ticks::Now();
        const uintptr_t obj = Load(path, why);
        const double ms = ticks::Us(ticks::Now() - start) / 1000;
        if (!obj) {
            Log("GHOST_LOADED %s NOT loaded in %.1f ms: %s%s", path.c_str(), ms, why.c_str(),
                g_broken ? " (no more loads in this session)" : "");
            if (g_broken) return;
            continue;
        }
        const bool rooted = ue::AddToRoot(obj);
        if (rooted) g_kept.emplace_back(path, obj);
        loaded = true;
        const std::string name = ue::ObjName(obj), wanted = settings::ObjectName(path);
        Log("GHOST_LOADED %s -> %s (%s) in %.1f ms, %s%s", path.c_str(), name.c_str(), ue::ClassName(obj).c_str(), ms,
            rooted ? "kept loaded for the session (root set)"
                   : "NOT kept (its object item was not found): loaded again at the next match",
            name == wanted ? "" : (" (not the '" + wanted + "' the path ends with)").c_str());
    }
    if (loaded) g_loads.fetch_add(1);
}

uint32_t Loads() { return g_loads.load(); }

}  // namespace zanzo::assets
