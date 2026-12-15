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
constexpr uint32_t kShifts[] = {0, 0x24};  // as is; or our struct 0x24 before theirs (+0x3B4 = +0x390 + 0x24)
constexpr uint64_t kMaxMoves = 20000;

uint32_t g_last[2] = {~0U, ~0U};  // game thread only: the move last logged per side

std::string Probe(uintptr_t p, uint32_t shift, uint32_t moveFrame) {
    const uintptr_t base = p + shift;
    const uintptr_t root = RdOr<uintptr_t>(base + kMoveset, 0);
    const uintptr_t moves = Plausible(root) ? RdOr<uintptr_t>(root + kMovesTable, 0) : 0;
    const uint64_t count = Plausible(root) ? RdOr<uint64_t>(root + kMovesTable + 8, 0) : 0;
    const uintptr_t cur = RdOr<uintptr_t>(base + kCurrentMove, 0);
    const uint32_t timer = RdOr<uint32_t>(base + kMoveTimer, 0);
    char b[256];
    if (!Plausible(moves) || count == 0 || count > kMaxMoves) {
        snprintf(b, sizeof b, "+%#x: no moveset (root %#llx)", shift, static_cast<unsigned long long>(root));
        return b;
    }
    const bool inTable = cur >= moves && cur < moves + count * kMoveSize && (cur - moves) % kMoveSize == 0;
    if (!inTable) {
        snprintf(b, sizeof b, "+%#x: %llu moves, current %#llx not a record of them, timer %u", shift,
                 static_cast<unsigned long long>(count), static_cast<unsigned long long>(cur), timer);
        return b;
    }
    char name[40] = {};
    const uintptr_t nameAddr = RdOr<uintptr_t>(cur + kNameAddr, 0);
    if (Plausible(nameAddr) && SafeCopy(name, nameAddr, sizeof name - 1))
        for (char& c : name)
            if (c && (c < 0x20 || c > 0x7E)) c = '?';
    snprintf(b, sizeof b, "+%#x: record #%llu of %llu '%s', active %u-%u (hitbox 0: %u-%u), timer %u (ours %u)", shift,
             static_cast<unsigned long long>((cur - moves) / kMoveSize), static_cast<unsigned long long>(count), name,
             RdOr<uint32_t>(cur + kActive, 0), RdOr<uint32_t>(cur + kActive + 4, 0),
             RdOr<uint32_t>(cur + kFirstHitbox, 0), RdOr<uint32_t>(cur + kFirstHitbox + 4, 0), timer, moveFrame);
    return b;
}

}  // namespace

void OnFrame(const uintptr_t players[2], const game::Offsets& o) {
    if (!settings::Current().logMoves) return;
    for (int s = 0; s < 2; ++s) {
        const uintptr_t p = players[s];
        const uint32_t move = RdOr<uint32_t>(p + o.move, ~0U);
        if (move == g_last[s] || move == ~0U) continue;
        g_last[s] = move;
        const uint32_t moveFrame = RdOr<uint32_t>(p + o.moveFrame, 0);
        std::string line;
        for (uint32_t shift : kShifts) line += (line.empty() ? "" : " | ") + Probe(p, shift, moveFrame);
        Log("MOVE_REC P%d move %u: %s", s + 1, move, line.c_str());
    }
}

}  // namespace zanzo::moves
