#pragma once
#include <string>
#include <variant>
#include <vector>

// Zanzo.ini, next to the .asi. Written with the defaults when missing; re-read when saved. A key missing from the
// file takes its default; a value that cannot be used keeps the one in force, and the log says why (NOT AS WRITTEN),
// so a typo while playing changes nothing.
namespace zanzo::settings {

struct Settings {
    bool enabled = true;    // the whole mod
    bool log = true;        // Zanzo.log written (on while the mod is in development)
    bool logMoves = false;  // every move change of both sides in the log
    bool ghosts = true;     // J1: a frozen copy of the fighter on every sidestep tap
    int ghostFrames = 20;   // how long a copy stays, in frames
    int ghostMaterial = 0;  // 0 = the ghost material, -1 = the fighter's own, N = the material numbered N in the log
    float ghostRed = 0.25F, ghostGreen = 0.6F, ghostBlue = 1.0F;  // the ghost's colour
    float ghostOpacity = 0.6F;                                    // the ghost's opacity when it appears
    bool ghostFade = true;                                        // its opacity goes down to 0 over ghost_frames
};

// One key of the ini: its name, the member it sets (its type says how the value is read), the comment written
// above it in the default ini, and the range of a number (a switch is 0 or 1).
struct Key {
    using Member = std::variant<bool Settings::*, int Settings::*, float Settings::*>;
    const char* name;
    Member member;
    const char* help;               // comment lines ('\n' between lines)
    const char* section = nullptr;  // starts a section of the default ini
    double lo = 0, hi = 1;
};
const std::vector<Key>& Keys();

// The settings in force (never freed: a reload publishes a new copy). Any thread.
const Settings& Current();
// Reads the ini (64 KiB at most), writing it first with the defaults if it is missing. `report` says what happened.
void Load(const std::wstring& path, std::string& report);
// Re-reads the ini if it changed since the last read; true when new settings are in force.
bool ReloadIfChanged(std::string& report);

// For the tests: the ini's text with the defaults, a text read over the settings in force, what is in force.
std::string DefaultText();
Settings Parse(const std::string& text, const Settings& previous, std::string& notes);
std::string Summary(const Settings& s);

}  // namespace zanzo::settings
