// Zanzo: native TEKKEN 8 mod loaded by the Ultimate ASI Loader (dinput8.dll): an afterimage of the fighter, left
// where an attack whiffed because they sidestepped it. Built on MishimaSparks' engine layer (T8_VFXMods).
// Both fighters are read every frame on the game thread (our function in the fighters' ProcessEvent vtable slot, in
// front of MishimaSparks' own hook when it is loaded too).
// Settings: Zanzo.ini (re-read when saved). Log: Zanzo.log, with log = 1 in the ini.
#include <windows.h>

#include <atomic>
#include <string>
#include <vector>

#include "fighters.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "mem.h"
#include "needs.h"
#include "settings.h"
#include "track.h"
#include "ue.h"
#include "version.h"

using namespace zanzo;

namespace {

HMODULE g_self;
Module g_exe;
uintptr_t g_rootStorage;
const game::Offsets g_off{};

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

unsigned long long Rva(uintptr_t a) { return g_exe.Contains(a) ? a - g_exe.base : 0; }
unsigned long long U(uintptr_t a) { return static_cast<unsigned long long>(a); }

std::string ModulePath(HMODULE m) {
    wchar_t p[MAX_PATH] = {};
    GetModuleFileNameW(m, p, MAX_PATH);
    return Narrow(p);
}

std::string FileVersion(HMODULE m) {
    wchar_t p[MAX_PATH] = {};
    GetModuleFileNameW(m, p, MAX_PATH);
    DWORD dummy, size = GetFileVersionInfoSizeW(p, &dummy);
    std::vector<char> buf(size ? size : 1);
    VS_FIXEDFILEINFO* fi = nullptr;
    UINT len = 0;
    if (!size || !GetFileVersionInfoW(p, 0, size, buf.data()) ||
        !VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&fi), &len) || !fi)
        return "?";
    char v[64];
    snprintf(v, sizeof v, "%u.%u.%u.%u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS),
             HIWORD(fi->dwFileVersionLS), LOWORD(fi->dwFileVersionLS));
    return v;
}

void LogGameAndLoaders() {
    Log("GAME exe=%s pid=%lu base=%#llx image_size=%#llx stamp=%#x build=%s", ModulePath(nullptr).c_str(),
        GetCurrentProcessId(), U(g_exe.base), U(g_exe.size), g_exe.stamp,
        *game::BuildName(g_exe) ? game::BuildName(g_exe) : "unknown (not one this version was made on)");
    if (HMODULE loader = GetModuleHandleW(L"dinput8.dll"))
        Log("ASI_LOADER %s version %s", ModulePath(loader).c_str(), FileVersion(loader).c_str());
    else
        Log("ASI_LOADER dinput8.dll not loaded (this .asi was loaded by something else)");
    Log("SELF %s", ModulePath(g_self).c_str());
}

// Safe mode: on a TEKKEN build this version was not made on, no call to the game until the player data looks right.
std::atomic<bool> g_gameCallsAllowed{false};
bool g_knownBuild = false;
bool g_exeLoaded = false;  // g_exe read (its build can be logged)
HMODULE g_mishimaSparks = nullptr;

// The other mods that work on the fighters: MishimaSparks (same hook slot as ours), T8VFX's T8Mods.
void FindOtherMods() {
    g_mishimaSparks = GetModuleHandleW(L"MishimaSparks.asi");
    if (g_mishimaSparks)
        Log("MISHIMASPARKS loaded too (%s, version %s): Zanzo's hook goes in front of its own", ModulePath(g_mishimaSparks).c_str(),
            FileVersion(g_mishimaSparks).c_str());
    else
        Log("MISHIMASPARKS not loaded");
    HMODULE t8 = GetModuleHandleW(L"T8Mods.asi");
    if (!t8) {  // T8VFX also installs T8Mods as dsound.dll next to the game exe, with T8Mods.ini beside it
        HMODULE ds = GetModuleHandleW(L"dsound.dll");
        wchar_t p[MAX_PATH] = {};
        if (ds && GetModuleFileNameW(ds, p, MAX_PATH)) {
            std::wstring dir(p);
            dir.resize(dir.find_last_of(L"\\/") + 1);
            if (GetFileAttributesW((dir + L"T8Mods.ini").c_str()) != INVALID_FILE_ATTRIBUTES) t8 = ds;
        }
    }
    if (t8)
        Log("T8MODS loaded too (%s)", ModulePath(t8).c_str());
    else
        Log("T8MODS not loaded");
}

// ---- game thread ----------------------------------------------------------------------------------------------
track::Tracker g_tracker("MOVE");

void OnFighterEvent(uintptr_t self, uintptr_t /*function*/, uintptr_t /*parms*/) {
    fighters::OnActorEvent(self);
    if (!settings::Current().enabled) return;
    uintptr_t players[2];
    if (game::Players(g_rootStorage, g_off, players)) g_tracker.Sample(players, g_off);
}

// ---- watch thread ---------------------------------------------------------------------------------------------
// MishimaSparks 0.5.0 puts its hook in the same slot, but only over the game's own function: hooked first, Zanzo
// would leave it without its sparks. With MishimaSparks loaded, Zanzo waits for its hook (5 s at most), then goes
// in front of it.
void WaitForMishimaSparks(uintptr_t vtable) {
    if (!g_mishimaSparks) return;
    for (int waited = 0; waited < 5000; waited += 100) {
        if (!hook::SlotModule(g_exe, vtable, ue::E.peSlot).empty()) return;  // not the game's function any more
        Sleep(100);
    }
    Log("HOOK waited 5 s for MishimaSparks' hook on vtable rva %#llx: not there, Zanzo hooks first (MishimaSparks "
        "cannot hook after it)", Rva(vtable));
}

void SetupMatch() {
    for (const fighters::Actor& a : fighters::FindActors()) {
        uintptr_t vt = RdOr<uintptr_t>(a.obj, 0);
        WaitForMishimaSparks(vt);
        std::string r;
        bool ok = hook::HookProcessEvent(g_exe, vt, ue::E.peSlot, r);
        Log("FIGHTER %s (%s) = %#llx vtable_rva=%#llx hook: %s%s", a.name.c_str(), a.cls.c_str(), U(a.obj), Rva(vt),
            ok ? "" : "FAILED ", r.c_str());
    }
    // Reflection first: reading a class's or a function's properties needs the FField layout. Whatever failed is
    // tried again at the next match.
    static bool layoutOk = false, fightersOk = false, inventoried = false;
    std::string r;
    if (!layoutOk) {
        uintptr_t fn = ue::FindObjects({"/Script/Niagara.NiagaraFunctionLibrary:SpawnSystemAttached"})[0];
        layoutOk = fn && ue::FindFieldLayout(fn, "SystemTemplate", r);
        Log("FFIELD_LAYOUT %s %s", layoutOk ? "found:" : "NOT FOUND (tried again at the next match):",
            fn ? r.c_str() : "SpawnSystemAttached not found");
        if (!layoutOk) return;
    }
    if (!fightersOk) {
        fightersOk = fighters::Init(r);
        Log("FIGHTERS_INIT %s %s", fightersOk ? "ok:" : "FAILED (tried again at the next match):", r.c_str());
    }
    if (!inventoried) {  // the classes, functions and properties of the next milestones (J0)
        inventoried = true;
        needs::LogInventory(r);
        Log("UNREAL_INVENTORY %s", r.c_str());
    }
}

// The player data check, once it has enough frames: on a known build it is only logged; on an unknown one the
// calls to the game wait for it (and stay off if the data does not look right).
void JudgePlayerData() {
    static bool judged = false;
    if (judged) return;
    track::DataCheck c = g_tracker.Check();
    track::DataVerdict v = track::Judge(c);
    if (v == track::DataVerdict::NotYet) return;
    judged = true;
    bool good = v == track::DataVerdict::Good;
    if (g_knownBuild)
        Log("DATA_CHECK %s: %s", good ? "the player data looks right" : "UNEXPECTED on this known build",
            track::Describe(c).c_str());
    else if (good) {
        g_gameCallsAllowed = true;
        Log("DATA_CHECK the player data looks right on this TEKKEN build: calls to the game on (%s)",
            track::Describe(c).c_str());
    } else
        Log("SAFE_MODE the player data does not look right on this TEKKEN build (%s): no call to the game until Zanzo "
            "is updated for it; what it reads is still logged", track::Describe(c).c_str());
}

void WatchMatches() {
    bool inMatch = false, active = false, first = true;
    std::string lost;
    for (;;) {
        JudgePlayerData();
        std::string r;
        if (settings::ReloadIfChanged(r)) {
            bool logOn = settings::Current().log;
            if (logOn && LogEnable(true)) {  // switched on while the game runs: the lines before it were not written
                Log("START %s v%s - %s (log switched on while the game runs)", ZZ_NAME, ZZ_VERSION, ZZ_STAGE);
                if (g_exeLoaded) LogGameAndLoaders();
                Log("STATE %s; %s", g_knownBuild ? "known TEKKEN build" : "unknown TEKKEN build",
                    g_gameCallsAllowed ? "calls to the game on" : "SAFE MODE (calls to the game held)");
            }
            Log("SETTINGS %s", r.c_str());
            if (!logOn && LogIsOn()) {
                Log("LOG switched off (log = 0 in Zanzo.ini)");
                LogEnable(false);
            }
            g_tracker.SetLogMoves(settings::Current().logMoves);
        }
        if (std::string now = hook::Lost(); now != lost) {
            lost = now;
            if (lost.empty())
                Log("HOOK back in place");
            else
                Log("HOOK_LOST another mod wrote over Zanzo's hook (Zanzo no longer sees the fighters): %s", lost.c_str());
        }
        fighters::ScanComponents();
        uintptr_t players[2] = {};
        bool now = game::Players(g_rootStorage, g_off, players);
        bool running = now && RdOr<uint32_t>(players[0] + g_off.frame, 0) != 0;
        if (now && !inMatch) Log("MATCH_FOUND root=%#llx (loading)", U(RdOr<uintptr_t>(g_rootStorage, 0)));
        if (running && !active) {
            Log("MATCH_RUNNING frame=%u", RdOr<uint32_t>(players[0] + g_off.frame, 0));
            if (first) FindOtherMods();
            Sleep(500);  // fighters finish spawning
            SetupMatch();
            first = false;
        }
        if (!now && inMatch) {
            Log("MATCH_LEFT hook_calls=%llu hook_faults=%llu", static_cast<unsigned long long>(hook::Calls()),
                static_cast<unsigned long long>(hook::Faults()));
            g_tracker.LogStatsAndReset();
        }
        inMatch = now;
        active = running;
        Sleep(100);
    }
}

DWORD WINAPI MainThread(LPVOID) {
    LogInit(g_self);
    std::string r;
    settings::Load(ModDir() + ModStem() + L".ini", r);  // written with the defaults if missing
    LogEnable(settings::Current().log);
    Log("START %s v%s - %s", ZZ_NAME, ZZ_VERSION, ZZ_STAGE);
    if (!LoadModule(GetModuleHandleW(nullptr), g_exe)) {
        Log("ERROR cannot read the game exe's headers: stopping");
        return 0;
    }
    g_exeLoaded = true;
    LogGameAndLoaders();
    g_knownBuild = *game::BuildName(g_exe) != 0;
    g_gameCallsAllowed = g_knownBuild;
    if (!g_knownBuild)
        Log("SAFE_MODE this TEKKEN 8 build is not one this version was made on: no call to the game until the player "
            "data is checked in the first match (a few seconds of play)");
    Log("SETTINGS %s", r.c_str());
    g_tracker.SetLogMoves(settings::Current().logMoves);

    bool globals = ue::FindGlobals(g_exe, r);
    Log("UE_GLOBALS %s", r.c_str());
    g_rootStorage = game::FindRootStorage(g_exe, r);
    Log("BATTLE_ROOT %s", g_rootStorage ? r.c_str() : ("NOT FOUND: " + r).c_str());
    if (!globals || !g_rootStorage) {
        Log("ERROR engine globals or battle root not found: stopping");
        return 0;
    }
    DWORD t0 = GetTickCount();
    while (!ue::Ready(r)) {
        if (GetTickCount() - t0 > 10 * 60 * 1000) {
            Log("UE_NOT_READY after 10 minutes: %s", r.c_str());
            return 0;
        }
        Sleep(250);
    }
    Log("UE_READY after %lu ms: %d objects, GUObjectArray rva %#llx, FNamePool rva %#llx", GetTickCount() - t0,
        ue::NumObjects(), Rva(ue::E.objects), Rva(ue::E.names));
    if (!ue::FindProcessEvent(g_exe, r)) {
        Log("ERROR ProcessEvent NOT FOUND: %s: stopping", r.c_str());
        return 0;
    }
    Log("PROCESS_EVENT %s", r.c_str());
    hook::SetCallback(&OnFighterEvent);
    WatchMatches();
    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
        HMODULE pinned;  // never unloaded while our threads run
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&DllMain), &pinned);
        if (HANDLE t = CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr)) CloseHandle(t);
    }
    return TRUE;
}
