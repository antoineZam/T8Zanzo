// Checks Zanzo.ini: the default text reads back as the defaults, a value that cannot be used keeps the one in force,
// a number out of range is clamped, an unknown key is reported, the evade rule's thresholds default to the rule's own
// and are read, the afterimage waits for an evade of either side unless evade and evade_sides say otherwise (a side
// that is none is refused), the ghost material's names and lists are read, ghost_base_path's object paths are read and
// what is no path is skipped, the black mist's keys (images and patterns, a path out of the folder refused, the
// texture parameters, a flipbook's frames, the scroll speeds) are read, Load writes the file when it is missing and
// refuses one over 64 KiB (its report saying only what it did), and ReloadIfChanged reads a save once the file is the
// same at two looks: a save caught half-way (emptied, then written at the same write time) is never put in force.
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

namespace {

// The time `seconds` from now, as a file's write time.
FILETIME SecondsOn(int seconds) {
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    ULARGE_INTEGER v{{t.dwLowDateTime, t.dwHighDateTime}};
    v.QuadPart += static_cast<ULONGLONG>(seconds) * 10000000;
    return {v.LowPart, v.HighPart};
}

// The file holds `text`, written at `when`.
void Save(const std::wstring& path, const std::string& text, FILETIME when) {
    {
        std::ofstream f(path.c_str(), std::ios::binary);
        f << text;
    }
    HANDLE h = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    SetFileTime(h, nullptr, nullptr, &when);
    CloseHandle(h);
}

}  // namespace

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
              r.justWindow == rule.justWindow && r.ahead == rule.ahead && rule.maxDistance == 130 &&
              rule.startAngle == 30 && rule.evadeAngle == 25 && rule.justWindow == 6 && rule.ahead == 5 &&
              settings::Summary(d).find("; evade_just_window 6; evade_ahead 5;") != std::string::npos,
          "the evade keys default to the rule's thresholds: 130 cm, 30 and 25 degrees, 6 frames, 5 frames ahead");
    notes.clear();
    s = settings::Parse(
        "evade_max_distance = 0\nevade_start_angle = 35.5\nevade_angle = 200\nevade_just_window = 3\n"
        "log_evade = 0\nevade_ahead = 0\n",
        d, notes);
    const evade::Rules set = settings::EvadeRules(s);
    Check(set.maxDistance == 0 && set.startAngle == 35.5F && set.evadeAngle == 180 && set.justWindow == 3 &&
              set.ahead == 0 && !s.logEvade &&
              notes.find("evade_angle = 200: outside 0-180, 180 used") != std::string::npos,
          "the evade keys read: any distance, 35.5 degrees, an angle over 180 clamped, 3 frames, none ahead, lines "
          "off:" +
              notes);
    notes.clear();
    s = settings::Parse("evade_ahead = 45\n", d, notes);
    Check(settings::EvadeRules(s).ahead == 30 &&
              notes.find("evade_ahead = 45: outside 0-30, 30 used") != std::string::npos &&
              settings::Summary(s).find("; evade_just_window 6; evade_ahead 30;") != std::string::npos,
          "evade_ahead past 30 frames clamped:" + notes);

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
    Check(d.ghostBase == "MI_CH_okm_exp_smf_body_c, MI_Eye_Blur_AO" && d.ghostColorParams == "Blur color" &&
              d.ghostOpacityParams == "Fade_Opacity, Opacity" && d.ghostScalars.empty() &&
              d.ghostBasePath == settings::kGhostBasePathPlaceholder,
          "the ghost material's defaults: E1 (Clive's, its fade), else the eye shadow's base, its colour and "
          "opacity; E1's path a placeholder");

    // ghost_base_path: object paths as the log gives them (black mist, M0), a package made the asset of its name; the
    // default placeholder and anything else that is no path skipped, as written.
    std::vector<std::string> skipped;
    Check(settings::ObjectPaths(d.ghostBasePath, skipped).empty() &&
              skipped == std::vector<std::string>{settings::kGhostBasePathPlaceholder},
          "the default is no path: nothing loaded, the placeholder skipped");
    notes.clear();
    s = settings::Parse(
        "ghost_base_path = /Game/Character/Item/okm/MI_CH_okm_exp_smf_body_c.MI_CH_okm_exp_smf_body_c, "
        "/Game/Effect/M_EF_Ant_Trail_TL ; E1, then a trail\n",
        d, notes);
    const std::vector<std::string> paths = settings::ObjectPaths(s.ghostBasePath, skipped);
    Check(notes.empty() && skipped.empty() &&
              paths ==
                  std::vector<std::string>{"/Game/Character/Item/okm/MI_CH_okm_exp_smf_body_c.MI_CH_okm_exp_smf_body_c",
                                           "/Game/Effect/M_EF_Ant_Trail_TL.M_EF_Ant_Trail_TL"} &&
              settings::ObjectName(paths[0]) == "MI_CH_okm_exp_smf_body_c" &&
              settings::ObjectName(paths[1]) == "M_EF_Ant_Trail_TL" && settings::ObjectName("MI_x") == "MI_x",
          "two paths read, the package one made its asset's, each object's name:" + notes);
    const std::vector<std::string> bad = {"MI_x",        "Game/MI_x",      "/MI_x",
                                          "/Game/",      "/Game//MI_x",    "/Game/MI_x.",
                                          "/Game/.MI_x", "/Game/A.B/MI_x", "/Game/MI_x.MI_x.MI_x",
                                          "/Game/MI x",  "/Game/\"MI_x\""};
    std::string list;
    for (const std::string& b : bad) list += b + ", ";
    Check(settings::ObjectPaths(list + "/Game/A/MI_y.MI_y", skipped) == std::vector<std::string>{"/Game/A/MI_y.MI_y"} &&
              skipped == bad,
          "no name, no root, an empty or dotted segment, two dots, a space, a quote: skipped, the good one kept");
    Check(settings::ObjectPaths("", skipped).empty() && skipped.empty(), "an empty list: nothing, nothing skipped");
    Check(settings::Summary(d).find("; ghost_base_path '" + std::string(settings::kGhostBasePathPlaceholder) + "'") !=
              std::string::npos,
          "the summary says the path list");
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
    s = settings::Parse("ghost_base = " + std::string(1100, 'M') + "\n", d, notes);
    Check(s.ghostBase == d.ghostBase && notes.find("longer than 1000") != std::string::npos,
          "a list longer than any is refused:" + notes);
    notes.clear();
    const std::string trails =
        "MI_EF_BLD_Okm_Trail_x, M_EF_BLD_Okm_Trail, M_EF_BLD_Okm_TrailYugami, M_CH_okm_exp_Eye_AO, "
        "MI_CH_okm_exp_smf_body_c, MI_Eye_Blur_AO, " +
        std::string(200, 'M');
    s = settings::Parse("ghost_base = " + trails + "\n", d, notes);
    Check(s.ghostBase == trails && settings::Names(s.ghostBase).size() == 7,
          "ghost_base takes a list of trail and eye bases over 200 characters:" + notes);
    Check(settings::Summary(d).find("ghost_color_params 'Blur color'") != std::string::npos,
          "the summary quotes the texts");

    // The black mist (M2): the mist by default, on every texture parameter of the base, 3 frames an image, no scroll.
    std::vector<std::string> refused;
    Check(d.ghostTexture == "Zanzo_mist.png" && d.ghostTextureParams == "*" && d.ghostTextureFrameTicks == 3 &&
              d.ghostTextureScroll.empty() &&
              settings::TextureItems(d.ghostTexture, refused) == std::vector<std::string>{"Zanzo_mist.png"} &&
              refused.empty() &&
              settings::DefaultText().find("\nghost_texture = Zanzo_mist.png\n") != std::string::npos &&
              settings::DefaultText().find("\nghost_texture_params = *\n") != std::string::npos,
          "black mist defaults: Zanzo_mist.png on every texture parameter (*), written so in a new ini");
    notes.clear();
    s = settings::Parse(
        "ghost_texture = Zanzo_mist_flip_*.png, Zanzo_mist_grey.png\nghost_texture_params = BaseTex, MaskTex\n"
        "ghost_texture_frame_ticks = 4\nghost_texture_scroll = PanU = 0.002, PanV=-0.001\n",
        d, notes);
    Check(notes.empty() &&
              settings::TextureItems(s.ghostTexture, refused) ==
                  std::vector<std::string>{"Zanzo_mist_flip_*.png", "Zanzo_mist_grey.png"} &&
              settings::Names(s.ghostTextureParams) == std::vector<std::string>{"BaseTex", "MaskTex"} &&
              s.ghostTextureFrameTicks == 4 && settings::NamedValues(s.ghostTextureScroll, pairs, why) &&
              pairs.size() == 2 && pairs[0].first == "PanU" && pairs[0].second == 0.002F && pairs[1].first == "PanV" &&
              pairs[1].second == -0.001F,
          "a flipbook pattern and a file, two texture parameters, 4 frames an image, two scroll speeds:" + notes);
    notes.clear();
    s = settings::Parse(
        "ghost_texture = ..\\..\\x.png\nghost_texture_scroll = PanU = fast\nghost_texture_frame_ticks = 0\n", d, notes);
    Check(s.ghostTexture == d.ghostTexture && s.ghostTextureScroll == d.ghostTextureScroll &&
              s.ghostTextureFrameTicks == 1 && notes.find("'..\\..\\x.png' not a file name") != std::string::npos &&
              notes.find("'PanU = fast' is not Name = number") != std::string::npos &&
              notes.find("ghost_texture_frame_ticks = 0: outside 1-600, 1 used") != std::string::npos,
          "a path out of the folder and a bad speed keep the values in force, 0 frames an image is 1:" + notes);
    notes.clear();
    s = settings::Parse("ghost_texture =\n", d, notes);
    Check(notes.empty() && s.ghostTexture.empty() && settings::TextureItems(s.ghostTexture, refused).empty(),
          "ghost_texture empty: no image, the base's own textures");

    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring path = std::wstring(tmp) + L"zanzo_settings_test.ini";
    DeleteFileW(path.c_str());
    std::string report;
    settings::Load(path, report);
    Check(report.rfind("written with the defaults; read: on", 0) == 0, "missing file written: " + report);
    Check(GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES, "the file exists");
    Check(!settings::ReloadIfChanged(report), "unchanged file: not re-read");
    // A save (its write time a second on: a new one for sure) is read once it is the same at two looks in a row (the
    // mod looks every tenth of a second).
    Save(path, "enabled = 0\r\nlog = 1\r\n", SecondsOn(1));
    Check(!settings::ReloadIfChanged(report) && settings::Current().enabled,
          "a save seen once: not read yet (it could be half-way)");
    bool reread = settings::ReloadIfChanged(report);  // before the message, which shows its report
    Check(reread && !settings::Current().enabled, "the same at the next look: re-read: " + report);
    Check(!settings::ReloadIfChanged(report), "and not again");
    // A save caught half-way, as an editor saves in place: the file emptied, then written, both at one write time
    // (NTFS takes it at the clock's tick: so in 176 of 200 saves measured on 2026-12-17). The empty text is never put
    // in force (it would give every key its default); the whole one is read, its size told it apart.
    const FILETIME tick = SecondsOn(2);
    Save(path, "", tick);
    Check(!settings::ReloadIfChanged(report) && !settings::Current().enabled, "emptied, seen once: not read");
    Save(path, "enabled = 0\r\nghost_delay = 12\r\n", tick);
    Check(!settings::ReloadIfChanged(report) && !settings::Current().enabled && settings::Current().ghostDelay == 8,
          "then written at the same write time, seen once: not read yet, nothing of the empty text in force");
    reread = settings::ReloadIfChanged(report);
    Check(reread && !settings::Current().enabled && settings::Current().ghostDelay == 12,
          "the same at the next look: the whole text read: " + report);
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
