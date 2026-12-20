#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Black mist, step M0: the ghost's bases loaded by their path (Zanzo.ini's ghost_base_path), so that a base one
// fighter brings (E1, Clive's character material) is there in every match. KismetSystemLibrary's MakeSoftObjectPath,
// Conv_SoftObjPathToSoftObjRef and LoadAsset_Blocking, on the game thread; each object loaded is kept loaded for the
// session (ue::AddToRoot), so a path is loaded once. ghost_base still names the base the ghost is built on.
// Step M2: the mist's images (Zanzo.ini's ghost_texture, files of the .asi's folder) made textures by
// KismetRenderingLibrary's ImportFileAsTexture2D, on the game thread, kept loaded for the session too; the ghosts put
// them in the base's texture parameters.
namespace zanzo::assets {

// Watch thread, once the FField layout is known: the library and its three functions, and ImportFileAsTexture2D. False
// (said in `report`) if one is missing or its parameters are not the expected ones: ghost_base_path, or ghost_texture,
// then loads nothing (each works without the other).
bool Init(std::string& report);
// Game thread, at a pass of a running match where calls are allowed (`match` counts the matches; `world` an object of
// the match's world, a fighter, 0 if none yet): at the first pass of each match, and at the first after
// ghost_base_path changed, loads each of its paths not kept loaded yet; likewise ghost_texture's images not loaded yet
// or saved since they were (GHOST_TEXTURE), once there is a world. Blocking: the frame waits for it (the lines say how
// long), at a match's first pass only (or after a save of the ini). A call that faults stops that kind of load for
// the session.
void Pass(uint32_t match, uintptr_t world);
// Any thread: how many passes loaded something new; the watch thread resolves the ghost's look again when it grows.
uint32_t Loads();

// Game thread: the mist's textures ghost_texture gives, in its order (several: a flipbook), the ones loaded; empty if
// none is (the ghost keeps its base's own textures). Each live, kept loaded for the session.
struct Texture {
    uintptr_t object = 0;
    std::string file, name;  // its file in the .asi's folder, the texture's object name (for the log)
};
const std::vector<Texture>& Textures();

}  // namespace zanzo::assets
