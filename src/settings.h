#pragma once
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "evade.h"

// Zanzo.ini, next to the .asi. Written with the defaults when missing; re-read when saved. A key missing from the
// file takes its default; a value that cannot be used keeps the one in force, and the log says why (NOT AS WRITTEN),
// so a typo while playing changes nothing.
namespace zanzo::settings {

// The default of ghost_base_path: not a path (skipped), to be replaced by E1's path once a log of a match with Clive
// gives it.
inline constexpr const char* kGhostBasePathPlaceholder = "PASTE_THE_PATH_OF_MI_CH_okm_exp_smf_body_c_FROM_ZANZO_LOG";

struct Settings {
    bool enabled = true;    // the whole mod
    bool log = true;        // Zanzo.log written (on while the mod is in development)
    bool logMoves = false;  // every move change of both sides in the log
    bool logState = false;  // the evade rule's fields of both sides in the log, at each change and first active frame
    bool logEvade = true;   // the evade rule's verdict on each attack in the log, their counts at each match's end
    bool record = false;    // both player structs at every frame into Zanzo-<date>-<time>.rec (J3 study)
    bool evade = true;      // an afterimage only when the evade rule says a fighter evaded; 0: every step
    std::string evadeSides = "both";  // whose evades show one: "both", "p1" or "p2"
    // The evade rule's thresholds: evade::Rules, whose defaults were measured in Practice, are theirs.
    float evadeMaxDistance = evade::Rules{}.maxDistance;
    float evadeStartAngle = evade::Rules{}.startAngle;
    float evadeAngle = evade::Rules{}.evadeAngle;
    int evadeJustWindow = static_cast<int>(evade::Rules{}.justWindow);
    int evadeAhead = static_cast<int>(evade::Rules{}.ahead);  // the anticipated verdict's frames ahead (0: none)
    bool ghosts = true;     // an afterimage of a fighter that evades by stepping aside, following its moves late
    int ghostFrames = 40;   // how long it stays once shown, in frames
    int ghostDelay = 8;     // how many frames late it follows the fighter
    int ghostMaterial = 0;  // 0 = the ghost material, -1 = the fighter's own, N = the material numbered N in the log
    float ghostRed = 0.25F, ghostGreen = 0.6F, ghostBlue = 1.0F;  // the ghost's colour
    float ghostOpacity = 0.6F;                                    // the ghost's opacity when it appears
    bool ghostFade = true;  // whole for the first half of ghost_frames, then its opacity goes down to 0
    // What the ghost material is made of, by name (Zanzo.log: MAT_ and SKEL_ lines), to try a base while playing.
    // The first loaded of a list: E1 (Clive's character material, grey with a fade of its own), else the eye shadow's
    // material, which every match loads.
    std::string ghostBase = "MI_CH_okm_exp_smf_body_c, MI_Eye_Blur_AO";
    std::string ghostColorParams = "Blur color";               // its colour parameters, set to the ghost's colour
    std::string ghostOpacityParams = "Fade_Opacity, Opacity";  // its opacity parameters, faded from ghost_opacity to 0
    std::string ghostScalars;  // other parameters set once: "Name = value, Name = value"
    // Bases loaded by their path at each match start and kept loaded (GHOST_LOADED): E1 in a match without Clive. Its
    // path is not known yet: a placeholder, skipped (not a path), until the log gives it (GHOST_PARAMS, SKEL_PARAMS).
    std::string ghostBasePath = kGhostBasePathPlaceholder;
    // Black mist (M2): images of the .asi's folder put in the base's texture parameters, loaded once a session
    // (GHOST_TEXTURE): a name, or a pattern of them for a flipbook (Zanzo_mist_flip_*.png), shown in turn.
    std::string ghostTexture = "Zanzo_mist.png";
    std::string ghostTextureParams = "*";  // the parameters given it; * = every one the base binds (GHOST_PARAMS)
    int ghostTextureFrameTicks = 3;        // a flipbook's frames per image
    std::string ghostTextureScroll;        // scalars moved each frame: "Name = speed, ..." (texture widths a frame)
};

// One key of the ini: its name, the member it sets (its type says how the value is read), the comment written
// above it in the default ini, the range of a number (a switch is 0 or 1), the words a text may be.
struct Key {
    using Member = std::variant<bool Settings::*, int Settings::*, float Settings::*, std::string Settings::*>;
    const char* name;
    Member member;
    const char* help;               // comment lines ('\n' between lines)
    const char* section = nullptr;  // starts a section of the default ini
    double lo = 0, hi = 1;          // a text: hi is its longest length
    const char* choices = nullptr;  // a text that is one of these words (separated by spaces), in any case
};
const std::vector<Key>& Keys();

// The settings in force (never freed: a reload publishes a new copy). Any thread.
const Settings& Current();
// The evade rule's thresholds they give.
evade::Rules EvadeRules(const Settings& s);
// Whether side `side`'s evades (0: P1's) show an afterimage (evade_sides).
bool EvadeSide(const Settings& s, int side);
// Reads the ini (64 KiB at most), writing it first with the defaults if it is missing. `report` says what happened.
void Load(const std::wstring& path, std::string& report);
// Re-reads the ini if it changed since the last read (its write time or its size) and was the same at the call before
// (a save caught half-way is not read), and did not change while being read; true when new settings are in force.
bool ReloadIfChanged(std::string& report);

// For the tests: the ini's text with the defaults, a text read over the settings in force, what is in force.
std::string DefaultText();
Settings Parse(const std::string& text, const Settings& previous, std::string& notes);
std::string Summary(const Settings& s);

// The names of a list ("Blur color, Opacity"), trimmed, the empty ones left out.
std::vector<std::string> Names(const std::string& list);
// The pairs of a list ("BaseTexTilingU = 0, ColorBoost = 2.5"); false, with the reason in `notes`, if one is not
// a name, '=' and a finite number.
bool NamedValues(const std::string& list, std::vector<std::pair<std::string, float>>& out, std::string& notes);

// The object paths of a list (ghost_base_path), in order: each item that reads as one, "/Game/Folder/MI_x.MI_x", or
// as a package, "/Game/Folder/MI_x", made "/Game/Folder/MI_x.MI_x" (the asset of the same name, as the engine saves
// one); the others in `skipped`, as written.
std::vector<std::string> ObjectPaths(const std::string& list, std::vector<std::string>& skipped);
// The name of the object such a path ends with: "MI_x".
std::string ObjectName(const std::string& path);
// ghost_texture's file names and patterns (mist::Items): what could reach out of the .asi's folder in `refused`.
std::vector<std::string> TextureItems(const std::string& list, std::vector<std::string>& refused);

}  // namespace zanzo::settings
