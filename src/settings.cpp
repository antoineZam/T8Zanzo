#include "settings.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <type_traits>

#include "mist.h"

namespace zanzo::settings {

const std::vector<Key>& Keys() {
    static const std::vector<Key> kKeys = {
        {.name = "enabled", .member = &Settings::enabled, .help = "1 = on / 0 = the whole mod off"},
        {.name = "log",
         .member = &Settings::log,
         .help = "1 = write Zanzo.log next to Zanzo.asi: what the mod finds in the game and what it decides, to\n"
                 "understand a problem or report it / 0 = no log",
         .section = "LOG"},
        {.name = "log_moves",
         .member = &Settings::logMoves,
         .help = "with log = 1: every move change of both sides too"},
        {.name = "log_state",
         .member = &Settings::logState,
         .help = "with log = 1: what the player data says of both fighters each time it changes, and at the\n"
                 "first active frame of each move (STATE lines): the attack and its kind, a sidestep, a hit or a\n"
                 "block, the move's active frames, where the fighter stands and faces, how far the other one is and\n"
                 "how far each is off the other's facing"},
        {.name = "log_evade",
         .member = &Settings::logEvade,
         .help = "with log = 1: the evade rule's verdict on each attack of both sides (EVADE or NO_EVADE lines, with\n"
                 "why, the distance, the angles and what the defender was doing), and their counts at the end of each\n"
                 "match (STATS EVADE lines); when an afterimage is shown or fades out for them (GHOST_SHOW,\n"
                 "GHOST_CANCEL);\n"
                 "the anticipated verdicts (evade_ahead: ANTICIPATE, ANTICIPATED, STATS ANTICIPATE lines)"},
        {.name = "record",
         .member = &Settings::record,
         .help = "1 = record both fighters' data at every frame into Zanzo-<date>-<time>.rec next to Zanzo.asi,\n"
                 "to find where the game keeps the sidestep, the attack and its outcome, where the fighters stand\n"
                 "and face (development: tools/find_fields.py reads it); each switch to 1 starts a new file / 0 = no\n"
                 "recording"},
        {.name = "evade",
         .member = &Settings::evade,
         .help = "the evade rule says whether an attack missed because the defender stepped aside (EVADE lines with\n"
                 "log_evade): an attack that touched nothing, not a throw nor homing, while the defender was in a\n"
                 "step when it started or at any frame of its start-up, within evade_max_distance. 1 = an afterimage\n"
                 "only then: each step is followed unseen, shown when the rule says it evaded an attack, dropped\n"
                 "otherwise / 0 = an afterimage on every step (the verdicts only in the log). From the next step",
         .section = "EVADE RULE"},
        {.name = "evade_sides",
         .member = &Settings::evadeSides,
         .help = "whose evades show an afterimage (evade = 1): both, p1 or p2",
         .hi = 4,
         .choices = "both p1 p2"},
        {.name = "evade_max_distance",
         .member = &Settings::evadeMaxDistance,
         .help = "how far the defender may be at the attack's first active frame, in cm (0 = any distance): farther,\n"
                 "the attack may have missed for its range (Reina's jab hit up to 110 cm and was blocked at 122)",
         .lo = 0,
         .hi = 1000},
        {.name = "evade_start_angle",
         .member = &Settings::evadeStartAngle,
         .help = "for the anticipated verdict only (evade_ahead; the rule's verdict, which knows whether the attack\n"
                 "touched, does not judge the line): how far off the attacker's facing the defender may be when the\n"
                 "attack starts, in degrees: farther, it is left to the verdict (an attack turns toward the defender\n"
                 "during its start-up: jabs that hit started up to 25 degrees off) / 180 = any angle",
         .lo = 0,
         .hi = 180},
        {.name = "evade_angle",
         .member = &Settings::evadeAngle,
         .help = "for the anticipated verdict only (evade_ahead): how far off the attacker's facing the defender\n"
                 "must be at the attack's first active frame, in degrees (evades seen: 38 to 73; a jab that missed a\n"
                 "defender stepping in line: 8)",
         .lo = 0,
         .hi = 180},
        {.name = "evade_just_window",
         .member = &Settings::evadeJustWindow,
         .help = "a step begun at most this many frames before the attack's first active frame makes a just evade\n"
                 "(JUST in the log)",
         .lo = 0,
         .hi = 60},
        {.name = "evade_ahead",
         .member = &Settings::evadeAhead,
         .help = "the anticipated verdict, given this many frames before the attack's first active frame, before its\n"
                 "contact can be known: an EVADE then shows the afterimage at once (ANTICIPATE lines with log_evade).\n"
                 "The defender counts as stepping if it was in a step when the attack started or at any frame since;\n"
                 "where both will be at the first active frame is extrapolated from their last frame\n"
                 "(evade_max_distance, evade_start_angle, evade_angle). If the attack then touches the defender, the\n"
                 "verdict refuses it or the attack ends before its first active frame, the afterimage fades out in 4\n"
                 "frames (GHOST_CANCEL); an evade it did not foresee is shown at the verdict (ANTICIPATED lines say\n"
                 "what the attack did and what the verdict said) / 0 = none: the afterimage at the verdict only",
         .lo = 0,
         .hi = 30},
        {.name = "ghosts",
         .member = &Settings::ghosts,
         .help =
             "1 = an afterimage of a fighter that evades an attack by stepping aside (evade = 1; on every step\n"
             "with evade = 0): the game's sidestep or sidewalk state, the CPU's and the dummy's steps too, none on\n"
             "a jump or a crouch. It follows the fighter ghost_delay frames late while fading out, stops where the\n"
             "fighter stops, follows its next movements / 0 = none",
         .section = "AFTERIMAGES"},
        {.name = "ghost_frames",
         .member = &Settings::ghostFrames,
         .help = "how long the afterimage stays once shown, in frames (60 = one second): shown when the evade rule\n"
                 "decides, 8 to 45 frames after the step began in Practice (on every step: from the step's start)",
         .lo = 1,
         .hi = 600},
        {.name = "ghost_delay",
         .member = &Settings::ghostDelay,
         .help = "how many frames late the afterimage replays the fighter's moves (1 to 30): it never catches up\n"
                 "with the fighter standing still, it waits on the last pose it replayed",
         .lo = 1,
         .hi = 30},
        {.name = "ghost_material",
         .member = &Settings::ghostMaterial,
         .help = "0 = the ghost material (translucent, tinted, fading) / -1 = the copies keep the fighter's own\n"
                 "materials / N = the material numbered N in Zanzo.log (MAT_BASE and MAT_INSTANCE lines) instead of\n"
                 "the ghost's: to try another one while playing",
         .lo = -1,
         .hi = 100000},
        {.name = "ghost_red",
         .member = &Settings::ghostRed,
         .help = "the ghost's colour: red, green and blue, 0 to 1 (above 1: brighter)",
         .lo = 0,
         .hi = 20},
        {.name = "ghost_green", .member = &Settings::ghostGreen, .help = "", .lo = 0, .hi = 20},
        {.name = "ghost_blue", .member = &Settings::ghostBlue, .help = "", .lo = 0, .hi = 20},
        {.name = "ghost_opacity",
         .member = &Settings::ghostOpacity,
         .help = "the ghost's opacity when it appears, 0 (invisible) to 1",
         .lo = 0,
         .hi = 1},
        {.name = "ghost_fade",
         .member = &Settings::ghostFade,
         .help = "1 = the ghost is shown whole for the first half of ghost_frames, then fades out / 0 = it stays as\n"
                 "it is, then goes"},
        {.name = "ghost_base",
         .member = &Settings::ghostBase,
         .help = "the material the ghost is built on (ghost_material = 0), by its name in Zanzo.log (MAT_BASE,\n"
                 "MAT_INSTANCE, SKEL_BASE, SKEL_CANDIDATE lines: a trail's instance such as one of\n"
                 "M_EF_BLD_Okm_Trail's, with its path for ghost_base_path). It must be loaded: the fighters of the\n"
                 "match bring theirs, and\n"
                 "ghost_base_path loads more. Several, separated by commas: the first one loaded (by default E1,\n"
                 "Clive's grey with its own fade, then MI_Eye_Blur_AO, the blue one every match loads)",
         .section = "GHOST MATERIAL",
         .hi = 1000},
        {.name = "ghost_base_path",
         .member = &Settings::ghostBasePath,
         .help = "materials loaded by their path at each match start and kept loaded for the session (GHOST_LOADED\n"
                 "lines say which and in how many ms), so that a base one fighter brings (E1, Clive's) is there in\n"
                 "every match: ghost_base still names the one the ghost is built on. A path as Zanzo.log gives it\n"
                 "(GHOST_PARAMS lines: 'path /Game/...', SKEL_PARAMS lines), e.g. /Game/Folder/MI_x.MI_x. Several,\n"
                 "separated by commas. An item that does not start with / is skipped: the default is a placeholder,\n"
                 "to replace with E1's path from the log of a match with Clive / empty = none",
         .hi = 1000},
        {.name = "ghost_color_params",
         .member = &Settings::ghostColorParams,
         .help = "the base's colour parameters, given the ghost's colour (several: separated by commas)",
         .hi = 400},
        {.name = "ghost_opacity_params",
         .member = &Settings::ghostOpacityParams,
         .help = "the base's opacity parameters, from ghost_opacity down to 0 (several: separated by commas)",
         .hi = 400},
        {.name = "ghost_scalars",
         .member = &Settings::ghostScalars,
         .help = "other parameters of the base, set when the ghost appears: Name = value, Name = value\n"
                 "(e.g. BaseTexTilingU = 0, BaseTexTilingV = 0 for a uniform colour); empty = none",
         .hi = 1000},
        {.name = "ghost_texture",
         .member = &Settings::ghostTexture,
         .help = "images put on the ghost material (black mist), files in the folder of Zanzo.asi, loaded once a\n"
                 "session (GHOST_TEXTURE lines: size, time) and again at a match start when a file was saved since.\n"
                 "A name (Zanzo_mist.png), or a pattern of names, * any characters, ? one (Zanzo_mist_flip_*.png):\n"
                 "several images are a flipbook, shown in turn in the order of their names, each for\n"
                 "ghost_texture_frame_ticks frames. Several items: separated by commas. Zanzo_test_checker.png and\n"
                 "Zanzo_test_uv.png show how the base lays a texture on each character / empty = none (the base's\n"
                 "own textures)",
         .section = "BLACK MIST",
         .hi = 1000},
        {.name = "ghost_texture_params",
         .member = &Settings::ghostTextureParams,
         .help = "the base's texture parameters given the image (several: separated by commas); * = every texture\n"
                 "parameter the base and its parents bind (GHOST_PARAMS says which: 'textures [...]'), to find the\n"
                 "one that reaches the colour or the opacity, then name only that one",
         .hi = 400},
        {.name = "ghost_texture_frame_ticks",
         .member = &Settings::ghostTextureFrameTicks,
         .help = "a flipbook's frames per image (60 = one second): 2 to 4 look like smoke",
         .lo = 1,
         .hi = 600},
        {.name = "ghost_texture_scroll",
         .member = &Settings::ghostTextureScroll,
         .help = "scalar parameters of the base moved every frame while the ghost is seen, to scroll its texture:\n"
                 "Name = speed, in texture widths a frame, the value kept in 0 to 1 (e.g. PanU = 0.002,\n"
                 "PanV = -0.001; two layers at different speeds look like smoke). Only parameters the base has\n"
                 "(GHOST_PARAMS 'scalars [...]') / empty = none",
         .hi = 1000},
    };
    return kKeys;
}

namespace {

std::atomic<const Settings*> g_current{nullptr};
std::mutex g_mu;  // Load / ReloadIfChanged
std::wstring g_path;
std::vector<const Settings*> g_all;  // every published copy, kept alive

// What the file is at a moment: its write time and its size. An editor that saves in place empties the file, then
// writes it, often within one tick of the system's clock: the write time seen while it is empty can be the final one,
// the size is not.
struct Stamp {
    uint64_t time = 0, size = 0;
    bool operator==(const Stamp&) const = default;
};
Stamp g_read;  // the file as its text in force was read
Stamp g_seen;  // the file at the last look

std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::string Num(double x) {
    char b[32];
    snprintf(b, sizeof b, "%g", x);
    return b;
}

std::string ValueText(const Key& k, const Settings& s) {
    return std::visit(
        [&](auto member) {
            using T = std::remove_cvref_t<decltype(s.*member)>;
            if constexpr (std::is_same_v<T, std::string>)
                return s.*member;
            else if constexpr (std::is_floating_point_v<T>)
                return Num(s.*member);
            else
                return std::to_string(static_cast<int>(s.*member));
        },
        k.member);
}

// A number: clamped into [lo, hi]; a value that is not a number keeps `keep` (the value in force). What was changed
// or refused goes to `notes`.
double Number(const std::string& key, const std::string& v, double lo, double hi, double keep, bool integer,
              std::string& notes) {
    char* end;
    double x = integer ? static_cast<double>(strtol(v.c_str(), &end, 10)) : strtod(v.c_str(), &end);
    if (end == v.c_str() || !Trim(end).empty() || !std::isfinite(x)) {  // "nan" and "inf" are not settings
        notes += " " + key + " = " + v + ": not a number, " + Num(keep) + " kept;";
        return keep;
    }
    if (x < lo || x > hi) {
        double c = x < lo ? lo : hi;
        notes += " " + key + " = " + v + ": outside " + Num(lo) + "-" + Num(hi) + ", " + Num(c) + " used;";
        return c;
    }
    return x;
}

// A text: kept as written (trimmed) if it fits in the key's longest length and holds no control character; otherwise
// `keep`. A list of pairs (ghost_scalars) must also read as one; a text with choices must be one of them (taken in
// lower case).
std::string Text(const Key& k, const std::string& v, const std::string& keep, std::string& notes) {
    const std::string key = k.name;
    const size_t longest = static_cast<size_t>(k.hi);
    const bool control =
        std::any_of(v.begin(), v.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
    if (v.size() > longest || control) {
        notes += " " + key + ": " +
                 (control ? "a control character" : "longer than " + Num(static_cast<double>(longest))) +
                 ", the value in force kept;";
        return keep;
    }
    if (k.choices) {
        std::string word = v;
        for (char& c : word) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        std::istringstream choices(k.choices);
        for (std::string choice; choices >> choice;)
            if (word == choice) return word;
        notes += " " + key + " = " + v + ": not one of " + k.choices + ", the value in force kept;";
        return keep;
    }
    if (key == "ghost_texture") {
        std::vector<std::string> refused;
        TextureItems(v, refused);
        if (!refused.empty()) {
            std::string list;
            for (const std::string& r : refused) list += " '" + r + "'";
            notes += " " + key + " = " + v + ":" + list +
                     " not a file name in the folder of Zanzo.asi (no path, no '..'), the value in force kept;";
            return keep;
        }
    }
    if (key == "ghost_scalars" || key == "ghost_texture_scroll") {
        std::vector<std::pair<std::string, float>> pairs;
        std::string why;
        if (!NamedValues(v, pairs, why)) {
            notes += " " + key + " = " + v + ":" + why + " the value in force kept;";
            return keep;
        }
    }
    return v;
}

void Publish(const Settings& s) {
    const Settings* p = new Settings(s);
    g_all.push_back(p);
    g_current = p;
}

bool StampOf(Stamp& out) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(g_path.c_str(), GetFileExInfoStandard, &a)) return false;
    out.time = (uint64_t{a.ftLastWriteTime.dwHighDateTime} << 32) | a.ftLastWriteTime.dwLowDateTime;
    out.size = (uint64_t{a.nFileSizeHigh} << 32) | a.nFileSizeLow;
    return true;
}

// The ini's text; false if it cannot be read or is larger than any ini (64 KiB).
bool ReadText(std::string& text) {
    constexpr std::streamoff kMaxBytes = std::streamoff{64} * 1024;
    std::ifstream f(g_path.c_str(), std::ios::binary | std::ios::ate);
    const std::streamoff size = f ? static_cast<std::streamoff>(f.tellg()) : -1;
    if (size < 0 || size > kMaxBytes) return false;
    text.resize(static_cast<size_t>(size));
    f.seekg(0);
    return static_cast<bool>(f.read(text.data(), size));
}

}  // namespace

std::string DefaultText() {
    const Settings d;
    std::ostringstream o;
    o << "; =====================================================================\n"
         ";  Zanzo.ini - settings of Zanzo.asi: an afterimage when an attack whiffs on your sidestep.\n"
         ";  Change a value and save: it applies in game at once (Zanzo.log says so).\n"
         ";  Delete this file to get the defaults back (it is written again at the next start).\n"
         "; =====================================================================\n";
    for (const Key& k : Keys()) {
        o << "\n";
        if (k.section) o << "; ---------------- " << k.section << " ----------------\n";
        std::istringstream help(k.help);
        std::string line;
        while (std::getline(help, line)) o << "; " << line << "\n";
        o << k.name << " = " << ValueText(k, d) << "\n";
    }
    return o.str();
}

Settings Parse(const std::string& text, const Settings& previous, std::string& notes) {
    Settings s;
    std::map<std::string, std::string> kv;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        size_t c = line.find_first_of(";#");
        if (c != std::string::npos) line.resize(c);
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        for (char& ch : k) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
        if (!k.empty()) kv[k] = v;
    }
    for (const auto& entry : kv) {  // not a structured binding: the lambda below captures the key and the value
        const std::string& key = entry.first;
        const std::string& value = entry.second;
        const Key* k = nullptr;
        for (const Key& c : Keys())
            if (key == c.name) k = &c;
        if (!k) {
            notes += " " + key + ": unknown key, ignored;";
            continue;
        }
        std::visit(
            [&](auto member) {
                using T = std::remove_cvref_t<decltype(s.*member)>;
                if constexpr (std::is_same_v<T, std::string>) {
                    s.*member = Text(*k, value, previous.*member, notes);
                } else {
                    double kept = static_cast<double>(previous.*member);
                    s.*member = static_cast<T>(Number(key, value, k->lo, k->hi, kept, std::is_integral_v<T>, notes));
                }
            },
            k->member);
    }
    return s;
}

std::vector<std::string> Names(const std::string& list) {
    std::vector<std::string> out;
    std::istringstream in(list);
    std::string item;
    while (std::getline(in, item, ','))
        if (std::string name = Trim(item); !name.empty()) out.push_back(name);
    return out;
}

bool NamedValues(const std::string& list, std::vector<std::pair<std::string, float>>& out, std::string& notes) {
    out.clear();
    for (const std::string& item : Names(list)) {
        const size_t eq = item.find('=');
        const std::string name = eq == std::string::npos ? "" : Trim(item.substr(0, eq));
        const std::string number = eq == std::string::npos ? "" : Trim(item.substr(eq + 1));
        char* end = nullptr;
        const double x = strtod(number.c_str(), &end);
        if (name.empty() || number.empty() || end == nullptr || *end != '\0' || !std::isfinite(x) ||
            std::abs(x) > 1e9) {
            notes += " '" + item + "' is not Name = number;";
            out.clear();
            return false;
        }
        out.emplace_back(name, static_cast<float>(x));
    }
    return true;
}

namespace {

// A character an object path may hold: letters, digits, _ - and the separators / and . (no space, no quote).
bool PathChar(char c) { return isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '/' || c == '.'; }

}  // namespace

std::vector<std::string> ObjectPaths(const std::string& list, std::vector<std::string>& skipped) {
    std::vector<std::string> out;
    skipped.clear();
    for (const std::string& item : Names(list)) {
        // "/Root/Folder/Name" or "/Root/Folder/Name.Name": a root and at least a name, no empty or "." segment, one
        // '.' at most, in the last segment, with a name after it.
        const size_t slash = item.find_last_of('/'), dot = item.find('.');
        const bool ok = item.size() >= 4 && item.size() <= 400 && item[0] == '/' && slash > 0 &&
                        slash + 1 < item.size() && std::all_of(item.begin(), item.end(), PathChar) &&
                        item.find("//") == std::string::npos && item[slash + 1] != '.' &&
                        (dot == std::string::npos ||
                         (dot > slash + 1 && dot + 1 < item.size() && item.find('.', dot + 1) == std::string::npos));
        if (!ok) {
            skipped.push_back(item);
            continue;
        }
        out.push_back(dot == std::string::npos ? item + "." + item.substr(slash + 1) : item);
    }
    return out;
}

std::string ObjectName(const std::string& path) {
    const size_t cut = path.find_last_of("./");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

std::vector<std::string> TextureItems(const std::string& list, std::vector<std::string>& refused) {
    return mist::Items(list, refused);
}

std::string Summary(const Settings& s) {
    std::string out = s.enabled ? "on" : "ALL OFF";
    for (const Key& k : Keys())
        if (std::string(k.name) != "enabled") {
            const bool text = std::holds_alternative<std::string Settings::*>(k.member);
            out += "; " + std::string(k.name) + " " + (text ? "'" + ValueText(k, s) + "'" : ValueText(k, s));
        }
    return out;
}

evade::Rules EvadeRules(const Settings& s) {
    return {.maxDistance = s.evadeMaxDistance,
            .startAngle = s.evadeStartAngle,
            .evadeAngle = s.evadeAngle,
            .justWindow = static_cast<uint32_t>(s.evadeJustWindow),
            .ahead = static_cast<uint32_t>(s.evadeAhead)};
}

bool EvadeSide(const Settings& s, int side) { return s.evadeSides == "both" || s.evadeSides == (side ? "p2" : "p1"); }

const Settings& Current() {
    const Settings* p = g_current.load();
    if (!p) {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_current.load()) Publish(Settings{});
        p = g_current.load();
    }
    return *p;
}

void Load(const std::wstring& path, std::string& report) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_path = path;
    report.clear();  // says what this load did, whatever the caller held
    std::string text, notes;
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::string def = DefaultText(), crlf;
        for (char c : def) {
            if (c == '\n') crlf += '\r';
            crlf += c;
        }
        std::ofstream f(path.c_str(), std::ios::binary);
        f << crlf;
        report = f ? "written with the defaults; " : "missing and cannot be written: defaults in force; ";
    }
    // Stamped before it is read: if it changes while being read, the next look sees a new stamp and reads it again.
    g_read = g_seen = Stamp{};
    if (StampOf(g_read)) g_seen = g_read;
    if (!ReadText(text)) {
        Publish(Settings{});
        report += "cannot be read (or over 64 KiB): defaults in force: " + Summary(*g_current.load());
        return;
    }
    Publish(Parse(text, Settings{}, notes));
    report += "read: " + Summary(*g_current.load()) + (notes.empty() ? "" : " | NOT AS WRITTEN:" + notes);
}

bool ReloadIfChanged(std::string& report) {
    std::lock_guard<std::mutex> lock(g_mu);
    Stamp now;
    if (g_path.empty() || !StampOf(now)) return false;
    // Read once it has changed and then stayed the same from one look to the next (a tenth of a second apart in the
    // mod), and only if it did not change while being read: a save caught half-way (an empty or cut text, the
    // defaults for every key missing) is never put in force.
    const bool settled = now == g_seen;
    g_seen = now;
    if (now == g_read || !settled) return false;
    std::string text, notes;
    Stamp after;
    if (!ReadText(text) || !StampOf(after) || after != now) return false;  // being written: next time
    g_read = now;
    Publish(Parse(text, *g_current.load(), notes));
    report = "re-read: " + Summary(*g_current.load()) + (notes.empty() ? "" : " | NOT AS WRITTEN:" + notes);
    return true;
}

}  // namespace zanzo::settings
