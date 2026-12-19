#pragma once
#include <cstdint>
#include <string>

// Black mist, step M0: the ghost's bases loaded by their path (Zanzo.ini's ghost_base_path), so that a base one
// fighter brings (E1, Clive's character material) is there in every match. KismetSystemLibrary's MakeSoftObjectPath,
// Conv_SoftObjPathToSoftObjRef and LoadAsset_Blocking, on the game thread; each object loaded is kept loaded for the
// session (ue::AddToRoot), so a path is loaded once. ghost_base still names the base the ghost is built on.
namespace zanzo::assets {

// Watch thread, once the FField layout is known: the library and its three functions. False (said in `report`) if one
// is missing or its parameters are not the expected ones: ghost_base_path then loads nothing.
bool Init(std::string& report);
// Game thread, at a pass of a running match where calls are allowed (`match` counts the matches): at the first pass
// of each match, and at the first after ghost_base_path changed, loads each of its paths not kept loaded yet. A
// blocking load: the frame waits for it (GHOST_LOADED lines say how long). A call that faults stops the loads for the
// session.
void Pass(uint32_t match);
// Any thread: how many passes loaded something new; the watch thread resolves the ghost's look again when it grows.
uint32_t Loads();

}  // namespace zanzo::assets
