// Runs the mod's load-time pattern scans on a game exe mapped from disk (not running), and prints what they find.
// Use it to check a new TEKKEN build before an in-game test:  build.bat test && build\static_scan.exe [exe]
#include <windows.h>

#include <cstdio>
#include <string>

#include "../src/game.h"
#include "../src/mem.h"
#include "../src/ue.h"

using namespace zanzo;

int wmain(int argc, wchar_t** argv) {
    const wchar_t* exe = argc > 1 ? argv[1]
                                  : L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\TEKKEN 8\\Polaris\\Binaries\\Win64\\"
                                    L"Polaris-Win64-Shipping.exe";
    // Mapped as an image (sections at their RVAs), read only, nothing runs.
    HMODULE h = LoadLibraryExW(exe, nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!h) {
        wprintf(L"cannot map %ls (error %lu)\n", exe, GetLastError());
        return 2;
    }
    void* base = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(h) & ~static_cast<uintptr_t>(3));
    Module m;
    if (!LoadModule(base, m)) {
        printf("cannot read the PE headers\n");
        return 2;
    }
    printf("stamp %#x, image size %#llx, build %s\n", m.stamp, static_cast<unsigned long long>(m.size),
           *game::BuildName(m) ? game::BuildName(m) : "unknown");
    char probe[8];
    bool safe = !SafeCopy(probe, 0x7FFF00000000ull, sizeof probe) && SafeCopy(probe, m.base, sizeof probe);
    printf("safe reads: %s\n", safe ?"ok (unmapped address refused, mapped one read)" : "BROKEN");
    std::string r;
    bool g = ue::FindGlobals(m, r);
    printf("engine globals: %s\n  %s\n", g ? "found" : "NOT FOUND", r.c_str());
    uintptr_t root = game::FindRootStorage(m, r);
    printf("battle root: %s\n  %s\n", root ? "found" : "NOT FOUND", r.c_str());
    FARPROC post = GetProcAddress(static_cast<HMODULE>(base), "?PostEvent@SoundEngine@AK@@YAIPEBD_KIP6AXW4AkCallbackType@@"
                                                              "PEAUAkCallbackInfo@@@ZPEAXIPEAUAkExternalSourceInfo@@I@Z");
    printf("Wwise PostEvent export: %s\n", post ? "found" : "not found (GetProcAddress needs a normally loaded module)");
    return safe && g && root ? 0 : 1;
}
