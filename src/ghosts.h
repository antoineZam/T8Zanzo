#pragma once
#include <cstdint>
#include <string>

#include "state.h"
#include "verdicts.h"

// The afterimage of a fighter that evades an attack by stepping aside: when the player data says a fighter starts a
// sidestep or a sidewalk (evade::StepWatch on the complex state, so the CPU's and the dummy's steps too, whose input
// word stays 0), an echo of the fighter replays its pose and its place ghost_delay frames late, unseen; it is shown
// when the evade rule says the fighter evades an attack (src/verdicts.*, evade::Cue: its anticipated EVADE,
// evade_ahead frames before the attack's first active frame, or else the verdict's EVADE once the active window is
// over), for ghost_frames from then, fading, and dropped unseen once its step is over with no attack on it left to
// judge. An evade shown that does not stand (the attack touches the fighter, the verdict refuses it, the attack ends
// before its first active frame, a rollback undoes it) fades the echo out (GHOST_CANCEL: 4 frames, then hidden, still
// followed), unless another evade shows it too; one again during the fade-out has it whole at once. With Zanzo.ini's
// evade = 0, every step's echo is shown from its first frame. When the fighter stops moving it stays on the last pose
// it replayed; when the fighter moves again (another step, a dash) it follows that too, from where it stopped
// (src/echo.* decides, frame by frame). A step during the echo does not start another one. A jump or a crouch is no
// step: no echo. The
// copies live in a host actor spawned at the start of each match: for each side a ring of ghost_delay + 1 copies (a
// copy can only take the pose of the moment), made a copy a frame from then, never all in one frame (an echo started
// before the ring is whole makes the copy it writes), each a PoseableMeshComponent for the body (posed from the
// fighter's MasterMesh) and components for the costume parts, attached to it and following its pose, and static mesh
// components for the rigid pieces (glasses, accessories), put where the originals are. Each frame of an echo, the copy
// shown before is hidden and takes the fighter's pose as it is now (where it stands is kept for when the copy is shown:
// most copies of a hidden echo never are), and the copy written ghost_delay frames ago is put in place and shown, once
// a pass's calls are made: the pose on screen changes once a frame at most, a reveal included. The copies take the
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

// What the echoes were after a pass, for its cost (main.cpp's STATS TIME): none, one followed unseen at least, one
// shown, one fading out after its reveal was withdrawn.
enum class Load : uint8_t { None, Hidden, Shown, Fading };
constexpr int kLoads = static_cast<int>(Load::Fading) + 1;

// Game thread, from the hook's callback, after the tracker saw a new frame and the evade rule judged it: spawns the
// host, starts a side's echo when its step begins, shows or fades out a side's echo as `rule` says of the side as the
// defender at this pass, plays a frame of each side's echo. `now`: the sides with a new frame (state::Read).
// callsAllowed is false in safe mode.
Load OnFrame(const state::Sides& now, const verdicts::Defenders& rule, bool callsAllowed);
// Game thread, while the mod is switched off (enabled = 0), when OnFrame no longer runs: whether an echo is still on
// or a copy still shown (two tests), and, at a pass with a new frame, SwitchOff ends the echoes (GHOST_ECHO ... the mod
// is switched off) and hides the copies shown.
bool AnyOn();
void SwitchOff(bool callsAllowed);

}  // namespace zanzo::ghosts
