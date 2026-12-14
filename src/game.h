#pragma once
#include <cstdint>
#include <string>

#include "mem.h"

// TEKKEN 8 battle data: the battle root and the two players in it.
namespace zanzo::game {

// Player memory layout (TEKKEN patch of 2026-11-11 and later; same values as mishima-pewgf/probe.py).
struct Offsets {
    uint32_t playerSlots = 0x30;  // root + 0x30 + side * 8 = player
    uint32_t move = 0x550;        // current move number
    uint32_t frame = 0x15C8;      // game frame counter
    uint32_t input = 0x2964;      // held directions (low nibble, relative to the side faced) and buttons
    uint32_t moveFrame = 0x3B4;   // frames spent in the current move (1 on its first frame)
};

// The TEKKEN build of the exe, by compile stamp and image size ("" if not one we know).
const char* BuildName(const Module& exe);
// The battle root's storage (a global holding the root pointer), by pattern; `how` says what was found.
uintptr_t FindRootStorage(const Module& exe, std::string& how);
// Both players of the current match, or false outside a match (as probe.py's Game.players).
bool Players(uintptr_t rootStorage, const Offsets& o, uintptr_t out[2]);

}  // namespace zanzo::game
