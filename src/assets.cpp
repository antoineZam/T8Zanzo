#include "assets.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "log.h"
#include "mem.h"
#include "mist.h"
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
Fn g_import{"/Script/Engine.KismetRenderingLibrary:ImportFileAsTexture2D"};  // black mist, M2

uintptr_t g_library = 0;        // Default__KismetSystemLibrary: the static functions are called on it
uintptr_t g_renderLibrary = 0;  // Default__KismetRenderingLibrary: ImportFileAsTexture2D's
std::atomic<bool> g_ready{false}, g_texturesReady{false};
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

// The mist's images (ghost_texture): each file imported, as it was then, and its texture, kept loaded; the textures
// the key gives now, in its order.
struct Imported {
    std::string file;
    uint64_t time = 0, size = 0;  // the file's write time and size when imported: a save since imports it again
    uintptr_t object = 0;
    std::string name;
};
std::vector<Imported> g_imported;
std::vector<Texture> g_textures;
uint32_t g_textureMatch = 0;
std::string g_textureList;  // the ghost_texture the last imports were for
bool g_textureListRead = false;
bool g_textureBroken = false;  // an import faulted: no more in this session

// A call of `fn` on `library`; a fault sets `broken` (no more loads of that kind).
bool Run(const Fn& fn, uintptr_t library, ue::Parms& p, std::string& why, bool& broken) {
    if (!p.Ok()) {
        why = std::string(fn.Name()) + ": " + p.Errors();
        return false;
    }
    if (Fault f; !ue::Call(library, fn.func, p.Data(), &f)) {
        why = std::string(fn.Name()) + (f.code ? ": the call faulted: " + Describe(f) : ": nothing to call");
        broken = broken || f.code != 0;
        return false;
    }
    return true;
}
bool Run(const Fn& fn, ue::Parms& p, std::string& why) { return Run(fn, g_library, p, why, g_broken); }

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

// The path functions (ghost_base_path): found with the parameters Load gives them; `report` says what was found.
bool InitPaths(std::string& report) {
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

// ImportFileAsTexture2D (ghost_texture): found with the parameters TexturePass gives it.
bool InitTextures(std::string& report) {
    const std::vector<uintptr_t> found =
        ue::FindObjects({"/Script/Engine.Default__KismetRenderingLibrary", g_import.path});
    if (!found[0] || !found[1]) {
        report = std::string("missing: ") + (found[0] ? g_import.path : "Default__KismetRenderingLibrary") +
                 " (ghost_texture loads nothing)";
        return false;
    }
    g_renderLibrary = found[0];
    g_import.func = found[1];
    g_import.layout = ue::Layout::For(found[1]);
    std::string unfit = g_import.layout.Ok() ? "" : " (" + g_import.layout.Error() + ")";
    const struct {
        const char* name;
        const char* type;
    } kParams[] = {
        {"WorldContextObject", "ObjectProperty"}, {"Filename", "StrProperty"}, {"ReturnValue", "ObjectProperty"}};
    for (const auto& k : kParams) {
        const ue::Param* p = g_import.layout.Find(k.name);
        if (!p || p->type != k.type)
            unfit += std::string(" ") + k.name + " (" + (p ? p->type : "missing") + ", not " + k.type + ")";
    }
    if (!unfit.empty()) {
        report = "ImportFileAsTexture2D's parameters not as expected:" + unfit + " (ghost_texture loads nothing)";
        return false;
    }
    report = "ImportFileAsTexture2D found";
    g_texturesReady.store(true, std::memory_order_release);
    return true;
}

// The paths of ghost_base_path not kept loaded yet, loaded (GHOST_LOADED).
void PathPass(uint32_t match) {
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

std::wstring Wide(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::string Utf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    const int n =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0)
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
    return out;
}

// The files of the .asi's folder (no folder), for ghost_texture's patterns.
std::vector<std::string> Folder() {
    std::vector<std::string> out;
    WIN32_FIND_DATAW d;
    const HANDLE h = FindFirstFileW((ModDir() + L"*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(Utf8(d.cFileName));
    } while (FindNextFileW(h, &d) && out.size() < 4096);
    FindClose(h);
    return out;
}

// "512x512" from the file's first bytes if it is a PNG, else "?x?" (ImportFileAsTexture2D reads other images too).
std::string SizeOf(const std::wstring& path) {
    unsigned char head[24] = {};
    DWORD got = 0;
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "?x?";
    const BOOL read = ReadFile(h, head, sizeof head, &got, nullptr);
    CloseHandle(h);
    uint32_t w = 0, hgt = 0;
    if (!read || !mist::PngSize(head, got, w, hgt)) return "?x?";
    return std::to_string(w) + "x" + std::to_string(hgt);
}

// The texture of one image of the .asi's folder: the one imported before if the file is the same, else imported now
// (GHOST_TEXTURE says how big and how long), kept loaded for the session; 0 with the reason said if there is none.
uintptr_t Import(const std::string& file, uintptr_t world, bool& changed) {
    const std::wstring path = ModDir() + Wide(file);
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) ||
        (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        Log("GHOST_TEXTURE %s not loaded (no such file in the folder of Zanzo.asi: %s)", file.c_str(),
            Utf8(ModDir()).c_str());
        return 0;
    }
    const uint64_t time = (uint64_t{a.ftLastWriteTime.dwHighDateTime} << 32) | a.ftLastWriteTime.dwLowDateTime;
    const uint64_t size = (uint64_t{a.nFileSizeHigh} << 32) | a.nFileSizeLow;
    Imported* before = nullptr;
    for (Imported& i : g_imported)
        if (i.file == file) before = &i;
    if (before && before->time == time && before->size == size && ue::IsLiveObject(before->object))
        return before->object;  // imported in an earlier match, the file the same
    if (size == 0 || size > 64ull * 1024 * 1024) {
        Log("GHOST_TEXTURE %s not loaded (%llu bytes: empty, or over 64 MiB)", file.c_str(),
            static_cast<unsigned long long>(size));
        return 0;
    }
    const std::string dims = SizeOf(path);
    const int32_t chars = static_cast<int32_t>(path.size() + 1);
    const FString string{path.c_str(), chars, chars};
    ue::Parms p(g_import.layout);
    p.Set("WorldContextObject", world, "ObjectProperty");
    p.Set("Filename", string, "StrProperty");
    std::string why;
    const uint64_t start = ticks::Now();
    const bool ran = Run(g_import, g_renderLibrary, p, why, g_textureBroken);
    const double ms = ticks::Us(ticks::Now() - start) / 1000;
    uintptr_t obj = 0;
    if (ran && (!p.Get("ReturnValue", obj) || !obj))
        why = "ImportFileAsTexture2D gave none: not an image it reads (PNG, JPEG, BMP, EXR...)?";
    if (!ran || !obj) {
        Log("GHOST_TEXTURE %s not loaded (%s) in %.1f ms%s", file.c_str(), why.c_str(), ms,
            g_textureBroken ? " (no more images in this session)" : "");
        return 0;
    }
    const bool rooted = ue::AddToRoot(obj);
    const std::string name = ue::ObjName(obj);
    Log("GHOST_TEXTURE %s -> %s (%s) %s in %.1f ms, %s%s", file.c_str(), name.c_str(), ue::ClassName(obj).c_str(),
        dims.c_str(), ms,
        rooted ? "kept loaded for the session (root set)" : "NOT kept (its object item was not found)",
        before ? " (the file was saved since its last import)" : "");
    if (!before) {
        g_imported.push_back({.file = file});
        before = &g_imported.back();
    }
    // A texture not kept is imported again at the next match (its stamp left 0); the one before stays loaded if it
    // was kept: a material may still show it.
    *before = {.file = file, .time = rooted ? time : 0, .size = rooted ? size : 0, .object = obj, .name = name};
    changed = true;
    return obj;
}

// ghost_texture's images: at a match's first pass with a world, and at the first after the key changed.
void TexturePass(uint32_t match, uintptr_t world) {
    if (!g_texturesReady.load(std::memory_order_acquire) || g_textureBroken || !world) return;
    const settings::Settings& st = settings::Current();
    if (match == g_textureMatch && g_textureListRead && st.ghostTexture == g_textureList) return;
    const bool listChanged = !g_textureListRead || st.ghostTexture != g_textureList;
    g_textureMatch = match;
    g_textureList = st.ghostTexture;
    g_textureListRead = true;
    std::vector<std::string> refused, unmatched;
    const std::vector<std::string> items = settings::TextureItems(st.ghostTexture, refused);
    const bool patterns = std::any_of(items.begin(), items.end(), mist::IsPattern);
    const std::vector<std::string> files =
        mist::Expand(items, patterns ? Folder() : std::vector<std::string>{}, unmatched);
    for (const std::string& item : refused)
        Log("GHOST_TEXTURE '%s' skipped: not a file name in the folder of Zanzo.asi", item.c_str());
    for (const std::string& item : unmatched)
        Log("GHOST_TEXTURE '%s' matches no image in the folder of Zanzo.asi (%s)", item.c_str(),
            Utf8(ModDir()).c_str());
    std::vector<Texture> now;
    bool changed = listChanged;
    for (const std::string& file : files) {
        const uintptr_t obj = Import(file, world, changed);
        if (g_textureBroken) break;
        if (!obj) continue;
        std::string name;
        for (const Imported& i : g_imported)
            if (i.object == obj) name = i.name;
        now.push_back({.object = obj, .file = file, .name = name});
    }
    if (now.size() != g_textures.size()) changed = true;
    for (size_t i = 0; i < now.size() && !changed; ++i) changed = now[i].object != g_textures[i].object;
    if (!changed) return;
    g_textures = std::move(now);
    std::string list;
    for (const Texture& t : g_textures) list += (list.empty() ? "" : ", ") + t.file;
    if (g_textures.empty())
        Log("GHOST_TEXTURE none in use (ghost_texture '%s'): the ghost keeps its base's own textures",
            st.ghostTexture.c_str());
    else
        LogLong("GHOST_TEXTURE ",
                "in use: " + std::to_string(g_textures.size()) + " image(s)" +
                    (g_textures.size() > 1
                         ? " (a flipbook, " + std::to_string(st.ghostTextureFrameTicks) + " frame(s) each)"
                         : std::string()) +
                    ": " + list);
}

}  // namespace

bool Init(std::string& report) {
    std::string paths, textures;
    const bool pathsOk = InitPaths(paths), texturesOk = InitTextures(textures);
    report = paths + " | " + textures;
    return pathsOk || texturesOk;
}

void Pass(uint32_t match, uintptr_t world) {
    PathPass(match);
    TexturePass(match, world);
}

uint32_t Loads() { return g_loads.load(); }

const std::vector<Texture>& Textures() { return g_textures; }

}  // namespace zanzo::assets
