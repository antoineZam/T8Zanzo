#include "recorder.h"

#include <share.h>
#include <windows.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "fighters.h"
#include "log.h"
#include "recfile.h"
#include "settings.h"
#include "ue.h"

namespace zanzo::recorder {

namespace {

constexpr uint64_t kMaxBytes = uint64_t{1} << 30;  // a file stops at 1 GiB
constexpr size_t kMaxPending = size_t{64} << 20;   // encoded, not written yet: a frame past this is dropped
constexpr int kVectorBytes = 24;                   // FVector and FRotator: 3 doubles in UE 5

recfile::Header g_header;           // set by Init, before any recording
std::atomic<bool> g_on{false};      // the game thread records
std::atomic<uint32_t> g_file{0};    // +1 at each file started: the game thread starts it with a whole frame
std::mutex g_mu;                    // g_pending
std::vector<uint8_t> g_pending;     // encoded by the game thread, for the watch thread to write
std::atomic<uint64_t> g_frames{0};  // frames encoded for this file
std::atomic<uint64_t> g_dropped{0};
// Where a fighter's position is (FindPoses), written before g_posesKnown.
int g_rootOffset = -1, g_locationOffset = -1, g_rotationOffset = -1;
std::atomic<bool> g_posesKnown{false};

// ---- game thread only -------------------------------------------------------------------------------------------
struct Game {
    recfile::Encoder enc;
    uint32_t file = 0, number = 0;
    uint64_t startMs = 0;
    uintptr_t player[2] = {};
    uint32_t readable[2] = {};              // bytes of each struct that can be read, asked when the struct changes
    uintptr_t actor[2] = {}, body[2] = {};  // the fighter holding each side, its MasterMesh (0: not known yet)
    std::vector<uint8_t> frame;
    bool restart = false;  // a frame was dropped: the next one is written whole
};
std::unique_ptr<Game> g_game;  // made at the first frame recorded (four buffers of 64 KiB)

// ---- watch thread only ------------------------------------------------------------------------------------------
FILE* g_out = nullptr;
std::string g_name;    // the file's name, for the log
uint64_t g_bytes = 0;  // written to it
bool g_held = false;   // no new file until record goes back to 0 (the last one could not be opened, or was full)

// A component's location and rotation relative to what it hangs from: 6 doubles, NaN if they cannot be read.
recfile::Pose PoseOf(uintptr_t component) {
    recfile::Pose p = recfile::Pose::Unknown();
    double v[6];
    if (Plausible(component) && SafeCopy(v, component + g_locationOffset, kVectorBytes) &&
        SafeCopy(v + 3, component + g_rotationOffset, kVectorBytes))
        memcpy(p.v, v, sizeof v);
    return p;
}

// Where the side's fighter is: its root component, its body. The body is asked of fighters (a lock and a copy) when the
// fighter changes, and every half second while its components are not known yet.
void PosesOf(Game& g, int s, recfile::Side& side) {
    const uintptr_t actor = fighters::Holding(s);
    if (!actor) return;
    if (actor != g.actor[s] || (!g.body[s] && g.number % 30 == 0)) {
        fighters::Look look;
        g.actor[s] = actor;
        g.body[s] = fighters::LookOf(s, look) && look.actor == actor ? look.body : 0;
    }
    side.root = PoseOf(RdOr<uintptr_t>(actor + g_rootOffset, 0));
    side.body = PoseOf(g.body[s]);
}

// What the game thread encoded, into the file; false if it cannot be written.
bool Write() {
    std::vector<uint8_t> out;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        out.swap(g_pending);
    }
    if (out.empty()) return true;
    g_bytes += out.size();
    return fwrite(out.data(), 1, out.size(), g_out) == out.size();
}

void Start() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[48];  // ASCII: widened below (snprintf, as everywhere: swprintf differs between MSVC and MinGW)
    const int at = snprintf(stamp, sizeof stamp, "-%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour,
                            t.wMinute, t.wSecond);
    // The name has a second's resolution: a recording already there (record 1, 0, 1 within a second) is never written
    // over, the new one takes -2, -3... ("x": created only if it is not there).
    std::wstring name;
    FILE* f = nullptr;
    for (int n = 1; !f && n <= 99 && at > 0; ++n) {
        if (n == 1)
            snprintf(stamp + at, sizeof stamp - static_cast<size_t>(at), ".rec");
        else
            snprintf(stamp + at, sizeof stamp - static_cast<size_t>(at), "-%d.rec", n);
        name = ModStem() + std::wstring(stamp, stamp + strlen(stamp));
        f = _wfsopen((ModDir() + name).c_str(), L"wbx", _SH_DENYWR);
        if (!f && errno != EEXIST) break;  // not a name already taken: no other name will do better
    }
    if (!f) {
        g_held = true;
        Log("RECORD cannot create %s next to the .asi: no recording (record = 0, then 1, to try again)",
            Ascii(name).c_str());
        return;
    }
    std::vector<uint8_t> head;
    recfile::WriteHeader(g_header, head);
    fwrite(head.data(), 1, head.size(), f);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_pending.clear();  // a frame encoded after the last file stopped
    }
    g_frames = 0;
    g_dropped = 0;
    g_out = f;
    g_name = Ascii(name);
    g_bytes = head.size();
    g_file.fetch_add(1, std::memory_order_release);
    g_on.store(true, std::memory_order_release);
    Log("RECORD started: %s, both player structs (%u bytes each) at every frame; record = 0 in Zanzo.ini stops it",
        g_name.c_str(), recfile::kSpan);
}

void Stop(const char* why) {
    g_on.store(false, std::memory_order_release);
    const bool written = Write();
    fclose(g_out);
    g_out = nullptr;
    Log("RECORD stopped (%s): %s, %llu frames, %.1f MB, %llu frame(s) dropped (written too slowly)", why,
        g_name.c_str(), static_cast<unsigned long long>(g_frames.load()),
        static_cast<double>(g_bytes) / (1024.0 * 1024.0), static_cast<unsigned long long>(g_dropped.load()));
    if (!written) Log("RECORD the end of %s could not be written (disk full?)", g_name.c_str());
}

}  // namespace

void Init(const Module& exe, const game::Offsets& o) {
    g_header.exeStamp = exe.stamp;
    g_header.exeSize = static_cast<uint32_t>(exe.size);
    g_header.move = o.move;
    g_header.moveFrame = o.moveFrame;
    g_header.frame = o.frame;
    g_header.input = o.input;
}

bool FindPoses(std::string& report) {
    const std::vector<uintptr_t> f = ue::FindObjects({"/Script/Engine.Actor", "/Script/Engine.SceneComponent"});
    int locationSize = -1, rotationSize = -1;
    for (const ue::Param& p : f[1] ? ue::Params(f[1]) : std::vector<ue::Param>{}) {
        if (p.name == "RelativeLocation") {
            g_locationOffset = p.offset;
            locationSize = p.size;
        } else if (p.name == "RelativeRotation") {
            g_rotationOffset = p.offset;
            rotationSize = p.size;
        }
    }
    g_rootOffset = f[0] ? ue::ParamOffset(f[0], "RootComponent") : -1;
    char b[200];
    snprintf(b, sizeof b,
             "Actor.RootComponent at %#x, SceneComponent.RelativeLocation at %#x (%d bytes), RelativeRotation at %#x "
             "(%d bytes)",
             g_rootOffset, g_locationOffset, locationSize, g_rotationOffset, rotationSize);
    report = b;
    const bool ok = g_rootOffset > 0 && g_locationOffset > 0 && g_rotationOffset > 0 && locationSize == kVectorBytes &&
                    rotationSize == kVectorBytes;
    if (!ok) report += ": not as expected (3 doubles each), the recordings have no position";
    g_posesKnown.store(ok, std::memory_order_release);
    return ok;
}

void OnFrame(const uintptr_t players[2]) {
    if (!g_on.load(std::memory_order_acquire)) return;
    if (!g_game) g_game = std::make_unique<Game>();
    Game& g = *g_game;
    const uint32_t file = g_file.load(std::memory_order_acquire);
    const uint64_t now = GetTickCount64();
    if (file != g.file) {  // a new file: its frames from 0, the first one whole
        g.file = file;
        g.number = 0;
        g.startMs = now;
        g.restart = true;
    }
    if (g.restart) {
        g.enc.Restart();
        g.restart = false;
    }
    recfile::Side sides[2];
    for (int s = 0; s < 2; ++s) {
        const uintptr_t p = players[s];
        if (p != g.player[s]) {  // another struct: how much of it can be read, asked once (the system, not a read)
            g.player[s] = p;
            g.readable[s] = static_cast<uint32_t>(ReadableBytes(p, recfile::kSpan)) & ~3U;
        }
        uint32_t* words = g.enc.Words(s);
        uint32_t n = g.readable[s];
        if (n && !SafeCopy(words, p, n)) {
            g.player[s] = 0;  // asked again at the next frame
            n = 0;
        }
        memset(words + n / 4, 0, recfile::kSpan - n);
        sides[s].player = p;
        sides[s].readable = n;
        if (g_posesKnown.load(std::memory_order_acquire)) PosesOf(g, s, sides[s]);
    }
    g.frame.clear();
    g.enc.Frame(g.number++, static_cast<uint32_t>(now - g.startMs), sides, g.frame);
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_pending.size() + g.frame.size() > kMaxPending) {  // the watch thread is behind: this frame is lost
        ++g_dropped;
        g.restart = true;
        return;
    }
    g_pending.insert(g_pending.end(), g.frame.begin(), g.frame.end());
    ++g_frames;
}

void Pump() {
    const bool want = settings::Current().record;
    if (!want) g_held = false;
    if (want && !g_out && !g_held) Start();
    if (!g_out) return;
    if (!Write()) {
        g_held = true;
        Stop("the file cannot be written, disk full?");
    } else if (!want) {
        Stop("record = 0");
    } else if (g_bytes >= kMaxBytes) {
        g_held = true;
        Stop("the file reached 1 GiB");
    }
}

}  // namespace zanzo::recorder
