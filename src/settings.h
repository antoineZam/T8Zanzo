#pragma once
#include <string>
#include <vector>

// Zanzo.ini, next to the .asi. Written with the defaults when missing; re-read when saved. A key missing from the
// file takes its default; a value that cannot be used keeps the one in force, and the log says why (NOT AS WRITTEN),
// so a typo while playing changes nothing.
namespace zanzo::settings {

struct Settings {
    bool enabled = true;    // the whole mod
    bool log = true;        // Zanzo.log written (on while the mod is in development)
    bool logMoves = false;  // every move change of both sides in the log
};

// One key of the ini: its name, the comment above it in the default ini, and the member it sets (one of them).
struct Key {
    const char* name;
    const char* help;                  // comment lines written above the key ('\n' between lines)
    const char* section;               // starts a section of the default ini when not null
    bool Settings::*flag = nullptr;    // 0 or 1
    int Settings::*whole = nullptr;    // a whole number in [lo, hi]
    float Settings::*real = nullptr;   // a number in [lo, hi]
    double lo = 0, hi = 1;
};
const std::vector<Key>& Keys();

// The settings in force (never freed: a reload publishes a new copy). Any thread.
const Settings& Current();
// Reads the ini, writing it first with the defaults if it is missing. `report` says what happened.
void Load(const std::wstring& path, std::string& report);
// Re-reads the ini if it changed since the last read; true when new settings are in force.
bool ReloadIfChanged(std::string& report);

// For the tests: the ini's text with the defaults, a text read over the settings in force, what is in force.
std::string DefaultText();
Settings Parse(const std::string& text, const Settings& previous, std::string& notes);
std::string Summary(const Settings& s);

}  // namespace zanzo::settings
