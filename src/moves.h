#pragma once
#include <cstdint>
#include <string>

#include "track.h"

// J3 study, logging only: whether the player struct leads to the move being played in the moveset, as TKMovesets
// documents it for this build (26651490: moveset root at +0x3B50, current move at +0x3E0, its frame at +0x390, move
// records of 0x448 bytes with their active window at +0x158). TKMovesets finds the player through another registry
// than our battle root, so its struct may start elsewhere than ours: the shift that makes its offsets land on a move
// record is searched, as is (+0) and 0x24 on first (our move frame is at +0x3B4 = +0x390 + 0x24), then the nearest,
// 4 by 4. If one does, the active window of every move is read from the game (DET-1 and DET-2 of the risk register):
// no frame data to learn by hand.
namespace zanzo::moves {

constexpr int kNoShift = 0x7FFFFFFF;  // no shift lands on a move record
constexpr int kSearch = 0x400;        // the shifts searched: up to kSearch either way

// Game thread, after the tracker saw a new frame: with log_moves on, one MOVE_REC line per move change of each side
// (the move and move frame the tracker read), and a MOVE_REC_SHIFT line when the shift is found (or changes).
void OnFrame(const uintptr_t players[2], const track::Tracker& tracker);

// For OnFrame and the tests. The shift from the player struct at `player` at which TKMovesets' offsets land on a
// move record (+0 and +0x24 first, then the nearest), or kNoShift.
int FindShift(uintptr_t player);
// What TKMovesets' offsets read at that shift: the record, its name and active window, its frame next to ours.
std::string Describe(uintptr_t player, int shift, uint32_t moveFrame);

}  // namespace zanzo::moves
