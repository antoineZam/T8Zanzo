#pragma once
#include <cstdint>

#include "game.h"
#include "mem.h"

// J3 study, with record = 1 in Zanzo.ini: both player structs, every game frame the tracker sees, written into
// Zanzo-<date>-<time>.rec next to the .asi (the format: src/recfile.h), to find offline where the game keeps the
// sidestep, the attack and its outcome (tools/find_fields.py). The game thread copies the structs and encodes them;
// the watch thread opens and closes the file as the setting says and writes what was encoded. Each switch to 1 starts
// a new file; a file stops at 1 GiB. Off, it costs one test a frame.
namespace zanzo::recorder {

// Watch thread, at load: what the file's header says (the exe, our offsets).
void Init(const Module& exe, const game::Offsets& o);
// Game thread, after the tracker saw a new frame: both structs into the recording, while one is on.
void OnFrame(const uintptr_t players[2]);
// Watch thread, at every pass: starts or stops a recording as the setting says, writes what the game thread encoded.
void Pump();

}  // namespace zanzo::recorder
