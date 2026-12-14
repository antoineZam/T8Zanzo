// Checks Zanzo.ini: the default text reads back as the defaults, a value that cannot be used keeps the one in force,
// a number out of range is clamped, an unknown key is reported, Load writes the file when it is missing and refuses
// one over 64 KiB (its report saying only what it did), and ReloadIfChanged reads it again once saved.
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "../src/settings.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

int wmain() {
    const settings::Settings d;
    std::string notes;

    settings::Settings s = settings::Parse(settings::DefaultText(), d, notes);
    Check(notes.empty() && s.enabled && s.log && !s.logMoves && s.ghosts && s.ghostFrames == 20 &&
              s.ghostMaterial == 0 && s.ghostOpacity > 0 && s.ghostFade,
          "default text = defaults, no note" + notes);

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
    s = settings::Parse("ghost_count = 2\n", d, notes);
    Check(notes.find("ghost_count: unknown key") != std::string::npos, "unknown key reported:" + notes);

    notes.clear();
    s = settings::Parse("", off, notes);
    Check(s.log && notes.empty(), "a key missing from the file takes its default");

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
