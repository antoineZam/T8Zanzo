// Runs the mod's load-time pattern scans on a game exe mapped from disk (not running), and prints what they find.
// Use it to check a new TEKKEN build before an in-game test:  build.bat test && build\static_scan.exe [exe]
// Exit code: 0 all found, 1 something not found, 2 the exe cannot be read, 77 no exe there (skipped).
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
        DWORD error = GetLastError();
        bool absent = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        wprintf(L"%ls %ls (error %lu)\n", absent ? L"skipped: no game exe at" : L"cannot map", exe, error);
        return absent ? 77 : 2;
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
    return safe && g && root ? 0 : 1;
}
