#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "track.h"

// What the player data says of a fighter at one frame, for the evade rule (src/evade.*): the fields TekkenBot reads
// (TEKKEN 8 fork, offsets of October 2024) found again on this build in the first recording (2026-12-15, Practice,
// Reina against Reina, record = 1 and tools/find_fields.py), and the active window of the move being played, read
// where TKMovesets documents this build (MOVE_REC_SHIFT found it at +0 the same evening). Measured values in the
// comments; the vault's note on the gradual plan of the detection has the details.
namespace zanzo::state {

// Build 26651490 (v3.03.02). TekkenBot's offsets moved by 0x20 to 0x48: fields were added before them since its build.
constexpr uint32_t kAttackType = 0x511;   // u32 at an odd byte: 0xA00005 high, 0x800002 mid, 0x200001 low, 0x60000A a
                                          // throw that took, 0xC00000 at rest; a throw tried is high (TekkenBot 0x4F1)
constexpr uint32_t kHitOutcome = 0x634;   // on the defender, for the whole reaction, 0 otherwise. Seen in game: 12 hit
                                          // standing, 10 counter hit standing (hit during its own move), 1 blocked
                                          // standing, 3 juggle, 4 screw, 9 and 16 (TekkenBot 0x5F0; 2 not seen yet)
constexpr uint32_t kSimpleState = 0x688;  // 3 or 1 standing, 2 blocking, 7 / 6 / 5 crouching, 25 airborne, 12 down,
                                          // 14 juggled, 20 rolling aside on the ground (TekkenBot 0x640)
constexpr uint32_t kStun = 0x68C;         // 0x100 getting hit or blocking (TekkenBot's 0x01000100 for a block is not
                                          // what this build shows: the hit outcome tells them apart) (TekkenBot 0x644)
// The complex state: 15 sidestep, 28 sidewalk, 16 recovering (the first frames of a step up, the end of a step), 11
// blocking, 12 walking, never 15 crouching or in a jump. 15 also comes with a side roll on the ground (simple state 20:
// the dummy's moves 436, 440, 449) and with an attack that starts by stepping aside (Reina's 1630, a mid), seen in game
// on 2026-12-16. For a move, how it tracks: 1 homing (a throw), 3 5 7 then 10 (TekkenBot 0x68C).
constexpr uint32_t kComplexState = 0x6D4;
constexpr uint32_t kCurrentMove = 0x3E0;   // the move record being played (TKMovesets); a defender's reaction is a
                                           // record of the attacker's moveset
constexpr uint32_t kActiveWindow = 0x158;  // in a move record: first and last active frames (0, 0: no hitbox)

// The raw values of the fighter whose player struct is at `player`, at one frame: the frame counter, move and move
// frame as the tracker read them, the rest read here.
struct Fighter {
    uintptr_t player = 0;
    uint32_t frame = 0, move = 0, moveFrame = 0;
    uint32_t attackType = 0, hitOutcome = 0, simpleState = 0, stun = 0, complexState = 0;
    uint32_t activeStart = 0, activeEnd = 0;
    bool operator==(const Fighter&) const = default;
};
// Both sides at one frame: a side with a new frame, or nothing.
using Sides = std::array<std::optional<Fighter>, 2>;

// Game thread, after the tracker saw a new frame: the sides it saw a new frame of, read once for every reader of the
// frame (the echo's trigger, the STATE lines). Nothing for a side whose fields cannot be read; the window is 0-0 if
// only the move record cannot.
Sides Read(const uintptr_t players[2], const track::Tracker& tracker);
// Whether two frames differ in more than the frame counter and the move frame (what a STATE line is written for).
bool Changed(const Fighter& before, const Fighter& now);
// "move 1552@1 active 10-10 | attack high | state 5 (linear) | outcome 0 (none) | simple 3 | stun 0": the raw values
// with what the evade rule makes of them.
std::string Describe(const Fighter& f);

// Game thread, after Read: with log_state on, a STATE line per side when its values change.
void OnFrame(const Sides& now);

}  // namespace zanzo::state
