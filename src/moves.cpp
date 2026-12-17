#include "moves.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "log.h"
#include "mem.h"
#include "settings.h"

namespace zanzo::moves {

namespace {

// The layout TKMovesets documents for build 26651490 (documentation only: offsets checked here, no code taken).
constexpr uint32_t kMoveset = 0x3B50;      // player: moveset root
constexpr uint32_t kCurrentMove = 0x3E0;   // player: the move record being played
constexpr uint32_t kMoveTimer = 0x390;     // player: its frame
constexpr uint32_t kMovesTable = 0x230;    // moveset: move records (pointer, then count)
constexpr uint32_t kMoveSize = 0x448;      // one move record
constexpr uint32_t kNameAddr = 0x40;       // move: its name (a C string)
constexpr uint32_t kActive = 0x158;        // move: active_start, then active_end (u32)
constexpr uint32_t kFirstHitbox = 0x160;   // move: hitbox 0's first and last active frames (u32)
constexpr int kFirstShifts[] = {0, 0x24};  // as is; or our struct 0x24 before theirs (+0x3B4 = +0x390 + 0x24)
constexpr uint64_t kMaxMoves = 20000;

uint32_t g_last[2] = {~0U, ~0U};  // game thread only: the move last logged per side
int g_shift = kNoShift;           // game thread only: the shift found (one struct layout per build)
int g_shiftLogged = kNoShift;     // the shift last said in the log (MOVE_REC_SHIFT)

uintptr_t At(uintptr_t p, int shift) { return static_cast<uintptr_t>(static_cast<intptr_t>(p) + shift); }

// "+0", "+0x24", "-0x40": a shift as the log writes it.
std::string ShiftText(int shift) {
    char b[16];
    snprintf(b, sizeof b, "%c%#x", shift < 0 ? '-' : '+', static_cast<unsigned>(shift < 0 ? -shift : shift));
    return b;
}

// Where TKMovesets' offsets lead from the player struct, shifted.
struct Reading {
    uintptr_t root = 0, moves = 0, cur = 0;
    uint64_t count = 0;
    bool HasMoveset() const { return Plausible(moves) && count != 0 && count <= kMaxMoves; }
    bool OnRecord() const {
        return HasMoveset() && cur >= moves && cur < moves + count * kMoveSize && (cur - moves) % kMoveSize == 0;
    }
};

Reading Read(uintptr_t p, int shift) {
    Reading r;
    const uintptr_t base = At(p, shift);
    r.root = RdOr<uintptr_t>(base + kMoveset, 0);
    if (!Plausible(r.root)) return r;
    r.moves = RdOr<uintptr_t>(r.root + kMovesTable, 0);
    r.count = RdOr<uint64_t>(r.root + kMovesTable + 8, 0);
    r.cur = RdOr<uintptr_t>(base + kCurrentMove, 0);
    return r;
}

}  // namespace

int FindShift(uintptr_t player) {
    for (int shift : kFirstShifts)
        if (Read(player, shift).OnRecord()) return shift;
    for (int d = 4; d <= kSearch; d += 4)
        for (int shift : {d, -d})
            if (shift != kFirstShifts[1] && Read(player, shift).OnRecord()) return shift;
    return kNoShift;
}

std::string Describe(uintptr_t player, int shift, uint32_t moveFrame) {
    const Reading r = Read(player, shift);
    const uint32_t timer = RdOr<uint32_t>(At(player, shift) + kMoveTimer, 0);
    const std::string at = ShiftText(shift);
    char b[256];
    if (!r.HasMoveset()) {
        snprintf(b, sizeof b, "%s: no moveset (root %#llx)", at.c_str(), static_cast<unsigned long long>(r.root));
        return b;
    }
    if (!r.OnRecord()) {
        snprintf(b, sizeof b, "%s: %llu moves, current %#llx not a record of them, timer %u", at.c_str(),
                 static_cast<unsigned long long>(r.count), static_cast<unsigned long long>(r.cur), timer);
        return b;
    }
    char name[40] = {};
    const uintptr_t nameAddr = RdOr<uintptr_t>(r.cur + kNameAddr, 0);
    if (Plausible(nameAddr) && SafeCopy(name, nameAddr, sizeof name - 1))
        for (char& c : name)
            if (c && (c < 0x20 || c > 0x7E)) c = '?';
    snprintf(b, sizeof b, "%s: record #%llu of %llu '%s', active %u-%u (hitbox 0: %u-%u), timer %u (ours %u)",
             at.c_str(), static_cast<unsigned long long>((r.cur - r.moves) / kMoveSize),
             static_cast<unsigned long long>(r.count), name, RdOr<uint32_t>(r.cur + kActive, 0),
             RdOr<uint32_t>(r.cur + kActive + 4, 0), RdOr<uint32_t>(r.cur + kFirstHitbox, 0),
             RdOr<uint32_t>(r.cur + kFirstHitbox + 4, 0), timer, moveFrame);
    return b;
}

void OnFrame(const uintptr_t players[2], const track::Tracker& tracker) {
    if (!settings::Current().logMoves || !LogIsOn()) return;  // nothing searched nor described for no log
    for (int s = 0; s < 2; ++s) {
        const uint32_t move = tracker.Move(s);
        if (!tracker.Fresh(s) || move == g_last[s]) continue;
        g_last[s] = move;
        const uintptr_t p = players[s];
        const uint32_t moveFrame = tracker.MoveFrame(s);
        // Searched until found, and again if the shift found stops landing on a record (a few thousand guarded
        // reads, once per move change, with log_moves only).
        if (g_shift == kNoShift || !Read(p, g_shift).OnRecord()) g_shift = FindShift(p);
        if (g_shift != kNoShift && g_shift != g_shiftLogged) {
            g_shiftLogged = g_shift;
            Log("MOVE_REC_SHIFT TKMovesets' player offsets land on a move record at %s from our player struct (P%d, "
                "move %u): read there from now on",
                ShiftText(g_shift).c_str(), s + 1, move);
        }
        if (g_shift != kNoShift)
            Log("MOVE_REC P%d move %u: %s", s + 1, move, Describe(p, g_shift, moveFrame).c_str());
        else
            Log("MOVE_REC P%d move %u: no shift up to %#x either way lands on a move record | %s | %s", s + 1, move,
                kSearch, Describe(p, kFirstShifts[0], moveFrame).c_str(),
                Describe(p, kFirstShifts[1], moveFrame).c_str());
    }
}

}  // namespace zanzo::moves
