// Zanzo: native TEKKEN 8 mod loaded by the Ultimate ASI Loader (dinput8.dll): an afterimage of the fighter, left
// where an attack whiffed because they sidestepped it. Built on MishimaSparks' engine layer (T8_VFXMods).
// Both fighters are read every frame on the game thread (our function in the fighters' ProcessEvent vtable slot, in
// front of MishimaSparks' own hook when it is loaded too).
// Settings: Zanzo.ini (re-read when saved). Log: Zanzo.log, with log = 1 in the ini.
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "assets.h"
#include "fighters.h"
#include "format.h"
#include "game.h"
#include "ghosts.h"
#include "hook.h"
#include "log.h"
#include "materials.h"
#include "mem.h"
#include "moves.h"
#include "needs.h"
#include "perf.h"
#include "recorder.h"
#include "settings.h"
#include "state.h"
#include "ticks.h"
#include "track.h"
#include "ue.h"
#include "verdicts.h"
#include "version.h"

using namespace zanzo;

namespace {

HMODULE g_self;
Module g_exe;
uintptr_t g_rootStorage;
const game::Offsets g_off{};

unsigned long long Rva(uintptr_t a) { return g_exe.Contains(a) ? a - g_exe.base : 0; }

// A loaded module's full path, as log text.
std::string PathText(HMODULE m) { return Ascii(ModulePath(m)); }

void LogGameAndLoaders() {
    const char* build = game::BuildName(g_exe);
    Log("GAME exe=%s pid=%lu base=%#llx image_size=%#llx stamp=%#x build=%s", PathText(nullptr).c_str(),
        GetCurrentProcessId(), Ull(g_exe.base), Ull(g_exe.size), g_exe.stamp,
        *build ? build : "unknown (not one this version was made on)");
    if (HMODULE loader = GetModuleHandleW(L"dinput8.dll"))
        Log("ASI_LOADER %s version %s", PathText(loader).c_str(), ModuleVersion(loader).c_str());
    else
        Log("ASI_LOADER dinput8.dll not loaded (this .asi was loaded by something else)");
    Log("SELF %s", PathText(g_self).c_str());
}

// Safe mode: on a TEKKEN build this version was not made on, no call to the game until the player data looks right.
std::atomic<bool> g_gameCallsAllowed{false};
bool g_knownBuild = false;
bool g_checkedBuild = false;  // an unknown build whose player data an earlier launch found right (Zanzo.checked)

// Zanzo.checked, next to the .asi: the unknown builds whose player data was found right (track::Checked).
std::wstring CheckedPath() { return ModDir() + ModStem() + L".checked"; }
std::string ReadChecked() {
    std::string text;
    const HANDLE h = CreateFileW(CheckedPath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return text;
    char b[4096];
    DWORD got = 0;
    if (ReadFile(h, b, sizeof b, &got, nullptr)) text.assign(b, got);
    CloseHandle(h);
    return text;
}
bool WriteChecked(const std::string& text) {
    const HANDLE h =
        CreateFileW(CheckedPath().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    const bool ok = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &put, nullptr) && put == text.size();
    CloseHandle(h);
    return ok;
}
std::string Today() {
    SYSTEMTIME t;
    GetSystemTime(&t);
    char b[16];
    snprintf(b, sizeof b, "%04u-%02u-%02u", unsigned{t.wYear}, unsigned{t.wMonth}, unsigned{t.wDay});
    return b;
}
bool g_exeLoaded = false;  // g_exe read (its build can be logged)
bool g_ghostsOk = false;   // ghosts::Init done (watch thread)
HMODULE g_mishimaSparks = nullptr;

// The other mods that work on the fighters: MishimaSparks (same hook slot as ours), T8VFX's T8Mods.
void FindOtherMods() {
    g_mishimaSparks = GetModuleHandleW(L"MishimaSparks.asi");
    if (g_mishimaSparks)
        Log("MISHIMASPARKS loaded too (%s, version %s): Zanzo's hook goes in front of its own",
            PathText(g_mishimaSparks).c_str(), ModuleVersion(g_mishimaSparks).c_str());
    else
        Log("MISHIMASPARKS not loaded");
    HMODULE t8 = GetModuleHandleW(L"T8Mods.asi");
    if (!t8) {  // T8VFX also installs T8Mods as dsound.dll next to the game exe, with T8Mods.ini beside it
        HMODULE ds = GetModuleHandleW(L"dsound.dll");
        std::wstring dir = ds ? ModulePath(ds) : std::wstring();
        if (!dir.empty()) {
            dir.resize(dir.find_last_of(L"\\/") + 1);
            if (GetFileAttributesW((dir + L"T8Mods.ini").c_str()) != INVALID_FILE_ATTRIBUTES) t8 = ds;
        }
    }
    if (t8)
        Log("T8MODS loaded too (%s)", PathText(t8).c_str());
    else
        Log("T8MODS not loaded");
}

// ---- game thread ----------------------------------------------------------------------------------------------
track::Tracker g_tracker("MOVE");
state::Latest g_latest;

// What the mod costs the game thread, counted at every pass of the hook and written when the match is left (STATS
// TIME): a pass without a new frame (the fighters' frame counters only), and one with a new frame, whole and in its
// parts: reading the fighters, the evade rule (and its passes that gave an anticipated verdict), the afterimage by
// what it held (no echo, an echo followed unseen, one shown, one fading out after a withdrawn reveal). And how
// regularly each fighter's frames come (from one game frame to the next).
struct PassTimes {
    perf::Stat idle, frame, reading, rule, ahead, echoes[ghosts::kLoads];  // echoes[ghosts::Load]
    perf::Intervals sides[2];
};
PassTimes g_time;
uint64_t g_ticksPerSecond = 0, g_frameTicks = 0;  // QueryPerformanceFrequency, a 60th of it (set before the hook)
uint64_t g_freshAt[2] = {};                       // game thread: when each side's last new frame came, and its number
uint32_t g_freshFrame[2] = {};
using ticks::Now;

void OnFighterEvent(uintptr_t self, uintptr_t /*function*/, uintptr_t /*parms*/) {
    const uint64_t start = Now();
    fighters::OnActorEvent(self);
    uintptr_t players[2];
    if (!settings::Current().enabled) {
        // Switched off: an echo still on ends at the fighters' next frame (calls only at a new frame), its copy hidden.
        if (ghosts::AnyOn() && game::Players(g_rootStorage, g_off, players) && g_tracker.Sample(players, g_off))
            ghosts::SwitchOff(g_gameCallsAllowed);
        return;
    }
    if (!game::Players(g_rootStorage, g_off, players) || !g_tracker.Sample(players, g_off)) {
        g_time.idle.Add(Now() - start);
        return;
    }
    for (int s = 0; s < 2; ++s) {
        if (!g_tracker.Fresh(s)) continue;
        const uint32_t frame = g_tracker.Frame(s);
        if (g_freshAt[s] && frame == g_freshFrame[s] + 1)  // the next game frame (no new round, no rollback)
            g_time.sides[s].Add(start - g_freshAt[s], g_frameTicks);
        g_freshAt[s] = start;
        g_freshFrame[s] = frame;
    }
    // The evade rule's fields of each side with a new frame, read once for every reader below.
    const state::Sides now = state::Read(players, g_tracker);
    g_latest.Update(players, now, start);  // and each side's latest reading, for the readers comparing both sides
    state::OnFrame(now, g_latest);         // with log_state, the evade rule's fields of both sides (STATE)
    const uint64_t read = Now();
    // The evade rule on both sides, once a game frame (EVADE lines), then the afterimage: an echo is shown at the pass
    // its EVADE is given.
    const verdicts::Defenders rule = verdicts::OnFrame(g_latest, g_tracker);
    const uint64_t judged = Now();
    const ghosts::Load load = ghosts::OnFrame(now, rule, g_gameCallsAllowed);
    const uint64_t shown = Now();
    moves::OnFrame(players, g_tracker);  // J3 study: with log_moves, the move record behind each move (MOVE_REC)
    recorder::OnFrame(players);          // J3 study: with record, both player structs into a file
    g_time.reading.Add(read - start);
    g_time.rule.Add(judged - read);
    if (rule[0].anticipated || rule[1].anticipated) g_time.ahead.Add(judged - read);
    g_time.echoes[static_cast<int>(load)].Add(shown - judged);
    g_time.frame.Add(Now() - start);
}

// Watch thread, when the match is left, e.g. (round numbers, not a measurement): "passes without a new frame 80000 x
// 0.5 us (max 10.0) | with one 7000 x 20.0 us (max 400.0): reading ..., rule ..., rule anticipating ..., no echo ...,
// echo hidden ..., echo shown ..., echo fading out ... | P1 frames 7000 x 16.7 ms (max 33.4), 0 under half a frame, 1
// over one and a half | P2 frames ...".
// Counted from 0 again.
std::string TimesTaken() {
    const uint64_t f = g_ticksPerSecond;
    PassTimes& t = g_time;
    return perf::Describe("passes without a new frame", t.idle.Take(), f) + " | " +
           perf::Describe("with one", t.frame.Take(), f) + ": " + perf::Describe("reading", t.reading.Take(), f) +
           ", " + perf::Describe("rule", t.rule.Take(), f) + ", " +
           perf::Describe("rule anticipating", t.ahead.Take(), f) + ", " +
           perf::Describe("no echo", t.echoes[static_cast<int>(ghosts::Load::None)].Take(), f) + ", " +
           perf::Describe("echo hidden", t.echoes[static_cast<int>(ghosts::Load::Hidden)].Take(), f) + ", " +
           perf::Describe("echo shown", t.echoes[static_cast<int>(ghosts::Load::Shown)].Take(), f) + ", " +
           perf::Describe("echo fading out", t.echoes[static_cast<int>(ghosts::Load::Fading)].Take(), f) + " | " +
           perf::Describe("P1 frames", t.sides[0].Take(), f) + " | " +
           perf::Describe("P2 frames", t.sides[1].Take(), f);
}

// ---- watch thread ---------------------------------------------------------------------------------------------
// MishimaSparks 0.5.0 puts its hook in the same slot, but only over the game's own function: hooked first, Zanzo
// would leave it without its sparks. With MishimaSparks loaded, Zanzo waits for its hook (5 s at most), then goes
// in front of it.
void WaitForMishimaSparks(uintptr_t vtable) {
    if (!g_mishimaSparks) return;
    for (int waited = 0; waited < 5000; waited += 100) {
        if (!hook::SlotModule(g_exe, vtable, ue::E.peSlot).empty()) return;  // not the game's function any more
        LogFlush();  // the game thread's lines meanwhile (the fighters of an earlier match are hooked)
        Sleep(100);
    }
    Log("HOOK waited 5 s for MishimaSparks' hook on vtable rva %#llx: not there, Zanzo hooks first (MishimaSparks "
        "cannot hook after it)",
        Rva(vtable));
}

void SetupMatch() {
    const std::vector<fighters::Actor> actors = fighters::FindActors();
    if (actors.empty()) Log("FIGHTER none: no PolarisCharacterActor found (tried again at the next match)");
    for (const fighters::Actor& a : actors) {
        uintptr_t vt = RdOr<uintptr_t>(a.obj, 0);
        WaitForMishimaSparks(vt);
        std::string r;
        bool ok = hook::HookProcessEvent(g_exe, vt, ue::E.peSlot, r);
        Log("FIGHTER %s (%s) = %#llx vtable_rva=%#llx hook: %s%s", a.name.c_str(), a.cls.c_str(), Ull(a.obj), Rva(vt),
            ok ? "" : "FAILED ", r.c_str());
    }
    fighters::RescanAll();  // the match's own components, not those seen at character select
    // Reflection first: reading a class's or a function's properties needs the FField layout. Whatever failed is
    // tried again at the next match.
    static bool layoutOk = false, fightersOk = false, posesOk = false, inventoried = false;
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
    if (fightersOk && !posesOk) {  // J3 study: where the fighters are, for the recordings
        posesOk = recorder::FindPoses(r);
        Log("RECORD_POSES %s", r.c_str());
    }
    if (fightersOk && !g_ghostsOk) {
        g_ghostsOk = ghosts::Init(r);
        Log("GHOSTS_INIT %s %s", g_ghostsOk ? "ok:" : "FAILED (no copy; tried again at the next match):", r.c_str());
    } else if (g_ghostsOk) {  // the match's fighters loaded their materials: names the settings give may be there now
        ghosts::ResolveLook(r);
        LogLong("GHOST_PARAMS ", r);
    }
    static bool assetsOk = false;
    if (fightersOk && !assetsOk) {  // black mist, M0: ghost_base_path, loaded by the game thread at the first pass
        assetsOk = assets::Init(r);
        Log("GHOST_LOADER %s %s", assetsOk ? "ok:" : "FAILED (tried again at the next match):", r.c_str());
    }
    if (g_ghostsOk) ghosts::NewMatch();
    if (!inventoried) {  // the classes, functions and properties of the next milestones (J0)
        inventoried = true;
        needs::LogInventory(r);
        Log("UNREAL_INVENTORY %s", r.c_str());
    }
    const size_t forgotten = materials::NewMatch();
    materials::LogInventory(r);  // J2 study: what was loaded with this match
    Log("MATERIALS_INVENTORY %s (%zu address(es) of objects gone since forgotten)", r.c_str(), forgotten);
    materials::LogSkinnedMaterials(r);  // and what the game draws on animated meshes
    Log("SKEL_MATERIALS %s", r.c_str());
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
    else if (g_checkedBuild) {  // the calls are on since the start: logged, and forgotten if wrong now
        if (!good && !WriteChecked(track::WithoutChecked(ReadChecked(), g_exe.stamp, g_exe.size)))
            Log("DATA_CHECK could not write %s", Ascii(CheckedPath()).c_str());
        Log("DATA_CHECK %s: %s",
            good ? "the player data looks right (as on the launch that remembered this build)"
                 : "UNEXPECTED on this build an earlier launch found right: forgotten "
                   "(the next launch starts in safe mode)",
            track::Describe(c).c_str());
    } else if (good) {
        g_gameCallsAllowed = true;
        const bool kept = WriteChecked(track::WithChecked(ReadChecked(), g_exe.stamp, g_exe.size, Today()));
        Log("DATA_CHECK the player data looks right on this TEKKEN build: calls to the game on (%s); %s",
            track::Describe(c).c_str(),
            kept ? "remembered in Zanzo.checked: the next launches start with the calls on"
                 : "NOT remembered (Zanzo.checked could not be written)");
    } else
        Log("SAFE_MODE the player data does not look right on this TEKKEN build (%s): no call to the game until Zanzo "
            "is updated for it; what it reads is still logged",
            track::Describe(c).c_str());
}

void WatchMatches() {
    game::MatchClock clock;
    bool first = true;
    std::string lost;
    for (;;) {
        LogFlush();  // what the game thread logged since the last tick
        JudgePlayerData();
        std::string r;
        if (settings::ReloadIfChanged(r)) {
            bool logOn = settings::Current().log;
            if (logOn && LogEnable(true)) {  // switched on while the game runs: the lines before it were not written
                Log("START %s v%s - %s (log switched on while the game runs)", ZZ_NAME, ZZ_VERSION, ZZ_STAGE);
                if (g_exeLoaded) LogGameAndLoaders();
                Log("STATE %s; %s",
                    g_knownBuild     ? "known TEKKEN build"
                    : g_checkedBuild ? "unknown TEKKEN build, checked by an earlier launch"
                                     : "unknown TEKKEN build",
                    g_gameCallsAllowed ? "calls to the game on" : "SAFE MODE (calls to the game held)");
            }
            Log("SETTINGS %s", r.c_str());
            if (!logOn && LogIsOn()) {
                Log("LOG switched off (log = 0 in Zanzo.ini)");
                LogEnable(false);
            }
            g_tracker.SetLogMoves(settings::Current().logMoves);
            if (g_ghostsOk) {  // the ghost material's parameters as the settings now name them
                ghosts::ResolveLook(r);
                LogLong("GHOST_PARAMS ", r);
            }
        }
        if (std::string lostNow = hook::Lost(); lostNow != lost) {
            lost = lostNow;
            if (lost.empty())
                Log("HOOK back in place");
            else
                Log("HOOK_LOST another mod wrote over Zanzo's hook (Zanzo no longer sees the fighters): %s",
                    lost.c_str());
        }
        fighters::ScanComponents();
        materials::WatchOverlays();  // J2 study
        recorder::Pump();            // J3 study: a recording started, written, stopped as Zanzo.ini says
        uintptr_t players[2] = {};
        bool now = game::Players(g_rootStorage, g_off, players);
        uint32_t frame = now ? RdOr<uint32_t>(players[0] + g_off.frame, 0) : 0;
        switch (clock.See(now, frame)) {
            case game::MatchClock::Event::Found:
                Log("MATCH_FOUND root=%#llx (loading) frame=%u", Ull(RdOr<uintptr_t>(g_rootStorage, 0)), frame);
                break;
            case game::MatchClock::Event::Started:
                Log("MATCH_RUNNING frame=%u", frame);
                if (first) FindOtherMods();
                Sleep(500);  // fighters finish spawning
                SetupMatch();
                first = false;
                break;
            case game::MatchClock::Event::Left:
                Log("MATCH_LEFT hook_calls=%llu hook_faults=%llu%s foreign_calls=%llu (game thread %lu)",
                    Ull(hook::Calls()), Ull(hook::Faults()),
                    hook::Faults() ? (" (the first: " + hook::FirstFault() + ")").c_str() : "", Ull(hook::Foreign()),
                    static_cast<unsigned long>(hook::GameThread()));
                g_tracker.LogStatsAndReset();
                Log("STATS TIME %s", TimesTaken().c_str());
                Log("GHOSTS %s", ghosts::MatchLeft().c_str());
                for (const std::string& line : verdicts::MatchLeft(g_ticksPerSecond))
                    if (settings::Current().logEvade) Log("STATS %s", line.c_str());
                break;
            case game::MatchClock::Event::None:
                break;
        }
        Sleep(100);
    }
}

DWORD WINAPI MainThread(LPVOID /*parameter*/) {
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
    recorder::Init(g_exe, g_off);
    g_knownBuild = *game::BuildName(g_exe) != 0;
    g_checkedBuild = !g_knownBuild && track::Checked(ReadChecked(), g_exe.stamp, g_exe.size);
    g_gameCallsAllowed = g_knownBuild || g_checkedBuild;
    if (g_checkedBuild)
        Log("SAFE_MODE not needed: this TEKKEN 8 build is not one this version was made on, but an earlier launch "
            "found its player data right (Zanzo.checked): calls to the game on from the first match (the data is "
            "checked again)");
    else if (!g_knownBuild)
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
    g_ticksPerSecond = ticks::PerSecond();
    g_frameTicks = g_ticksPerSecond / 60;
    hook::SetCallback(&OnFighterEvent);
    WatchMatches();
    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
        HMODULE pinned;  // never unloaded while our threads run
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&DllMain), &pinned);
        if (HANDLE t = CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr)) CloseHandle(t);
    } else if (reason == DLL_PROCESS_DETACH && reserved) {  // the process exits (pinned, it is never unloaded before)
        LogAtExit();
    }
    return TRUE;
}
