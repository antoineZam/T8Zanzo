#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "ue.h"

// J2 study, logging only: the materials a ghost could use. A packaged game draws a material on an animated mesh only
// if it was built for one, so the candidates are the translucent materials the game has loaded and the overlay
// materials it sets on the fighters itself (Heat, Rage...).
namespace zanzo::materials {

// Watch thread, at each match start once the FField layout is known: logs the loaded translucent surface materials
// not logged yet (MAT_BASE) and the instances made from them, with their parameter names (MAT_INSTANCE), each with a
// number (one count for both, kept for the session). `report` sums it up.
void LogInventory(std::string& report);
// Watch thread, at each match start before the inventory: the addresses the study keeps of objects that are gone are
// forgotten (the session's numbering stays). How many.
size_t NewMatch();
// Any thread: the material numbered n in the log, and its name; false if no such number.
bool Candidate(int n, uintptr_t& material, std::string& name);
// Any thread: " (parent MI_y < M_z, scalars 3, vectors 5, textures 2)": a material instance's parents up to its base
// and how many parameters of each kind it carries, for the diagnosis (GHOST_MATERIALS); " (parent -, ...)" before
// the first inventory.
std::string InstanceInfo(uintptr_t m);
// Watch thread: a material and what it is made from, for the log (GHOST_PARAMS): "path /Game/F/MI_x.MI_x; MI_x
// (MaterialInstanceConstant: scalars [...] vectors [...] textures [BaseTex = T_y (Texture2D 512x512, compression 0)])
// < M_z (Material, Masked)": the path ghost_base_path takes, and each instance's parameter names with the textures
// it binds (black mist, M0).
std::string Details(uintptr_t m);
// Watch thread: the texture parameters a material and its parents bind (their TextureParameterValues, from the
// material down to its base material), each name once, in that order, with its FName: what ghost_texture_params = *
// gives the mist (black mist, M2). A parameter the base material declares and no instance sets is not among them:
// reflection does not show a cooked material's own parameters.
std::vector<std::pair<std::string, ue::FName>> TextureParams(uintptr_t m);
// Any thread: the first numbered material with that name, and its number; false if none is (or not yet).
bool Named(const char* name, uintptr_t& material, int& number);
// Watch thread: a loaded material or material instance with that name: the numbered one if there is one (`number`
// its number), otherwise any (`number` 0), by a pass over all objects; 0 if none is loaded.
uintptr_t Find(const std::string& name, int& number);
// Watch thread, at each match start: logs the base materials drawn on the game's animated meshes and not logged yet,
// with their blend mode and an example (SKEL_BASE): those are built for animated meshes, unlike the effect materials
// the J2 trials put on the copies (drawn grey and opaque). For the black mist, a base worth trying as the ghost's (not
// opaque nor masked, or named like a trail, a fade or "PHK") also gets, for each of its first 4 instances, a
// SKEL_CANDIDATE line: where it is drawn, its path and its parameters down to the base (materials::Details); at most
// 48 lines per match, once per base.
void LogSkinnedMaterials(std::string& report);
// Watch thread, every tick: logs the overlay material of each of the fighters' mesh components when it changes
// (OVERLAY), and asks for an inventory of what was loaded meanwhile; for a new fighter, the parameter names of the
// material instances it draws (SKEL_PARAMS).
void WatchOverlays();

}  // namespace zanzo::materials
