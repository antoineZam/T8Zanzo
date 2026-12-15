#pragma once
#include <cstdint>

#include "game.h"

// J3 study, logging only: whether the player struct leads to the move being played in the moveset, as TKMovesets
// documents it for this build (26651490: moveset root at +0x3B50, current move at +0x3E0, its frame at +0x390, move
// records of 0x448 bytes with their active window at +0x158). Our struct's move frame is at +0x3B4, 0x24 past +0x390:
// both readings are tried, as is (+0) and shifted by 0x24, and the one that lands on a move record says which. If one
// does, the active window of every move is read from the game (DET-1 and DET-2 of the risk register): no frame data
// to learn by hand.
namespace zanzo::moves {

// Game thread, after the tracker saw a new frame: with log_moves on, one MOVE_REC line per move change of each side.
void OnFrame(const uintptr_t players[2], const game::Offsets& o);

}  // namespace zanzo::moves
