// Checks Zanzo.ini: the default text reads back as the defaults, a value that cannot be used keeps the one in force,
// a number out of range is clamped, an unknown key is reported, the evade rule's thresholds default to the rule's own
// and are read, the afterimage waits for an evade of either side unless evade and evade_sides say otherwise (a side
// that is none is refused), the ghost material's names and lists are read, Load writes the file when it is missing and
// refuses one over 64 KiB (its report saying only what it did), and ReloadIfChanged reads it again once saved.
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "../src/settings.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

int wmain() {
    const settings::Settings d;
    std::string notes;

    settings::Settings s = settings::Parse(settings::DefaultText(), d, notes);
    Check(notes.empty() && s.enabled && s.log && !s.logMoves && !s.logState && s.logEvade && !s.record && s.ghosts &&
              s.ghostFrames == 40 && s.ghostDelay == 8 && s.ghostMaterial == 0 && s.ghostOpacity > 0 && s.ghostFade,
          "default text = defaults, no note" + notes);

    // The evade rule's thresholds: the rule's own defaults (measured in Practice), read and clamped as any number.
    const evade::Rules r = settings::EvadeRules(s), rule;
    Check(r.maxDistance == rule.maxDistance && r.startAngle == rule.startAngle && r.evadeAngle == rule.evadeAngle &&
              r.justWindow == rule.justWindow && rule.maxDistance == 130 && rule.startAngle == 30 &&
              rule.evadeAngle == 25 && rule.justWindow == 6,
          "the evade keys default to the rule's thresholds: 130 cm, 30 and 25 degrees, 6 frames");
    notes.clear();
    s = settings::Parse(
        "evade_max_distance = 0\nevade_start_angle = 35.5\nevade_angle = 200\nevade_just_window = 3\n"
        "log_evade = 0\n",
        d, notes);
    const evade::Rules set = settings::EvadeRules(s);
    Check(set.maxDistance == 0 && set.startAngle == 35.5F && set.evadeAngle == 180 && set.justWindow == 3 &&
              !s.logEvade && notes.find("evade_angle = 200: outside 0-180, 180 used") != std::string::npos,
          "the evade keys read: any distance, 35.5 degrees, an angle over 180 clamped, 3 frames, lines off:" + notes);

    // The afterimage only on an evade, of both sides, unless the ini says otherwise; evade_sides is one of its words.
    Check(d.evade && d.evadeSides == "both" && settings::EvadeSide(d, 0) && settings::EvadeSide(d, 1),
          "by default the afterimage waits for an evade, of either side");
    notes.clear();
    s = settings::Parse("evade = 0\nevade_sides = P2\n", d, notes);
    Check(notes.empty() && !s.evade && s.evadeSides == "p2" && !settings::EvadeSide(s, 0) && settings::EvadeSide(s, 1),
          "evade = 0 (every step), the dummy's evades only (written P2, read p2):" + notes);
    notes.clear();
    s = settings::Parse("evade_sides = left\n", s, notes);
    Check(s.evadeSides == "p2" &&
              notes.find("evade_sides = left: not one of both p1 p2, the value in force kept") != std::string::npos,
          "a side that is none keeps the one in force:" + notes);
    s = settings::Parse("evade_sides = p1\n", d, notes);
    Check(settings::EvadeSide(s, 0) && !settings::EvadeSide(s, 1) &&
              settings::Summary(s).find("; evade 1; evade_sides 'p1'; evade_max_distance 130;") != std::string::npos,
          "P1's evades only, as the summary says: " + settings::Summary(s));

    settings::Settings off = d;
    off.log = false;
    notes.clear();
    s = settings::Parse("log = yes\nlog_moves = 1\n", off, notes);
    Check(!s.log && s.logMoves && notes.find("not a number") != std::string::npos,
          "not a number keeps the value in force:" + notes);

    notes.clear();
    s = settings::Parse("enabled = 7 ; comment\nLOG_MOVES = 0\n", d, notes);
    Check(s.enabled && notes.find("outside 0-1, 1 used") != std::string::npos, "out of range clamped:" + notes);

    notes.clear();
    s = settings::Parse("ghosts = 0\nghost_frames = 0\n", d, notes);
    Check(!s.ghosts && s.ghostFrames == 1 && notes.find("ghost_frames = 0: outside 1-600, 1 used") != std::string::npos,
          "copies off, a duration under one frame clamped:" + notes);

    notes.clear();
    s = settings::Parse("ghost_delay = 0\n", d, notes);
    Check(s.ghostDelay == 1 && notes.find("ghost_delay = 0: outside 1-30, 1 used") != std::string::npos,
          "a delay under one frame clamped:" + notes);
    notes.clear();
    s = settings::Parse("ghost_delay = 45\n", d, notes);
    Check(s.ghostDelay == 30 && notes.find("ghost_delay = 45: outside 1-30, 30 used") != std::string::npos,
          "a delay over the ring clamped:" + notes);

    notes.clear();
    s = settings::Parse("ghost_count = 2\n", d, notes);
    Check(notes.find("ghost_count: unknown key") != std::string::npos, "unknown key reported:" + notes);

    notes.clear();
    s = settings::Parse("", off, notes);
    Check(s.log && notes.empty(), "a key missing from the file takes its default");

    // The ghost material by name: texts kept as written (trimmed), lists read item by item.
    Check(d.ghostBase == "MI_Eye_Blur_AO" && d.ghostColorParams == "Blur color" && d.ghostOpacityParams == "Opacity" &&
              d.ghostScalars.empty(),
          "the ghost material's defaults: the eye shadow's base, its colour and opacity");
    notes.clear();
    s = settings::Parse(
        "ghost_base = M_EF_Ant_Trail_TL\nghost_color_params = BaseTexColor, BaseTex2Color\n"
        "ghost_opacity_params = ALPHA\nghost_scalars = BaseTexTilingU = 0, BaseTexTilingV=0 , ColorBoost = 2.5\n",
        d, notes);
    std::vector<std::pair<std::string, float>> pairs;
    std::string why;
    Check(notes.empty() && s.ghostBase == "M_EF_Ant_Trail_TL" &&
              settings::Names(s.ghostColorParams) == std::vector<std::string>{"BaseTexColor", "BaseTex2Color"} &&
              settings::Names(s.ghostOpacityParams) == std::vector<std::string>{"ALPHA"} &&
              settings::NamedValues(s.ghostScalars, pairs, why) && pairs.size() == 3 &&
              pairs[0].first == "BaseTexTilingU" && pairs[0].second == 0.0F && pairs[1].first == "BaseTexTilingV" &&
              pairs[2].first == "ColorBoost" && pairs[2].second == 2.5F,
          "a trail base, two colour parameters, three other parameters:" + notes + why);
    Check(settings::Names(" , a ,, b c ,") == std::vector<std::string>{"a", "b c"} && settings::Names("").empty(),
          "a list's empty items are left out, a name may hold a space");
    notes.clear();
    s = settings::Parse("ghost_scalars = ALPHA = x, Tiling = 0\nghost_opacity_params =\n", d, notes);
    Check(s.ghostScalars == d.ghostScalars && s.ghostOpacityParams.empty() &&
              notes.find("'ALPHA = x' is not Name = number") != std::string::npos,
          "a bad pair keeps the list in force, an empty list is allowed:" + notes);
    Check(!settings::NamedValues("A = nan", pairs, why) && !settings::NamedValues("= 1", pairs, why) &&
              !settings::NamedValues("A 1", pairs, why) && pairs.empty(),
          "not a number, no name, no '=': refused, nothing kept");
    notes.clear();
    s = settings::Parse("ghost_base = " + std::string(300, 'M') + "\n", d, notes);
    Check(s.ghostBase == d.ghostBase && notes.find("longer than 200") != std::string::npos,
          "a name longer than any is refused:" + notes);
    Check(settings::Summary(d).find("ghost_color_params 'Blur color'") != std::string::npos,
          "the summary quotes the texts");

    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring path = std::wstring(tmp) + L"zanzo_settings_test.ini";
    DeleteFileW(path.c_str());
    std::string report;
    settings::Load(path, report);
    Check(report.rfind("written with the defaults; read: on", 0) == 0, "missing file written: " + report);
    Check(GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES, "the file exists");
    Check(!settings::ReloadIfChanged(report), "unchanged file: not re-read");
    Sleep(50);
    {
        std::ofstream f(path.c_str(), std::ios::binary);
        f << "enabled = 0\r\nlog = 1\r\n";
    }
    HANDLE h = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    FILETIME later;
    GetSystemTimeAsFileTime(&later);
    reinterpret_cast<ULARGE_INTEGER*>(&later)->QuadPart += 10000000;  // one second on: a new write time for sure
    SetFileTime(h, nullptr, nullptr, &later);
    CloseHandle(h);
    bool reread = settings::ReloadIfChanged(report);  // before the message, which shows its report
    Check(reread && !settings::Current().enabled, "saved file re-read: " + report);
    {
        std::ofstream f(path.c_str(), std::ios::binary);
        f << "enabled = 0\r\n" << std::string(size_t{70} * 1024, ';');
    }
    settings::Load(path, report);  // report still holds the re-read above: Load replaces it
    Check(report.rfind("cannot be read (or over 64 KiB)", 0) == 0 && settings::Current().enabled,
          "a file over 64 KiB is not read, the defaults are in force: " + report);
    DeleteFileW(path.c_str());

    return testing::Verdict();
}
