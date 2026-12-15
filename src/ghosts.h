#pragma once
#include <cstdint>
#include <string>

#include "game.h"
#include "track.h"

// The afterimage, on a sidestep tap (no evade check yet): an echo of the fighter that replays its pose and its place
// ghost_delay frames late, fading, hidden ghost_frames after the tap. When the fighter stops moving it stays on the
// last pose it replayed; when the fighter moves again (another step, a dash) it follows that too, from where it stopped
// (src/echo.* decides, frame by frame). A tap during the echo does not start another one. The copies
// live in a host actor spawned at the start of each match: for each side a ring of ghost_delay + 1 copies (a copy can
// only take the pose of the moment), each a PoseableMeshComponent for the body (posed from the fighter's MasterMesh)
// and components for the costume parts, attached to it and following its pose, and static mesh components for the
// rigid pieces (glasses, accessories), put where the originals are. Each frame of an echo, the copy shown before is
// hidden and takes the fighter as it is now, and the copy written ghost_delay frames ago is shown. The copies take the
// material the fighter shows in each slot and its custom primitive data (the customisation's colours), or the side's
// ghost material, built on the base Zanzo.ini names (ghost_base) and faded out. Every game call is made on the game
// thread, from the hook's callback; the first one that fails turns the copies off until the next match.
namespace zanzo::ghosts {

// Watch thread, once the FField layout is known: the classes and functions the copies need. False if one is missing.
bool Init(std::string& report);
// Watch thread, at the start of each match (after fighters::RescanAll): the game thread spawns the host at its next
// frame.
void NewMatch();
// Watch thread, after Init: finds the ghost material's parameter names the settings give (ghost_color_params,
// ghost_opacity_params, ghost_scalars) in the name pool, for the copies shown from now on. Again when the settings
// change and at each match start (a name is in the pool once a loaded material has it). `report` says what was found.
void ResolveLook(std::string& report);
// Watch thread, when the match is left: no more game calls until the next one (the level takes the host away). What
// the match did, for the log.
std::string MatchLeft();

// Game thread, from the hook's callback, after the tracker saw a new frame: spawns the host, starts an echo on a
// sidestep tap, plays a frame of each side's echo. callsAllowed is false in safe mode.
void OnFrame(const uintptr_t players[2], const game::Offsets& o, const track::Tracker& tracker, bool callsAllowed);

}  // namespace zanzo::ghosts
