// Checks Zanzo.ini: the default text reads back as the defaults, a value that cannot be used keeps the one in force,
// a number out of range is clamped, an unknown key is reported, Load writes the file when it is missing and refuses
// one over 64 KiB, and ReloadIfChanged reads it again once saved.
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "../src/settings.h"

using namespace zanzo;

int wmain() {
    int fails = 0;
    auto check = [&](bool ok, const std::string& what) {
        printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
        fails += !ok;
    };
    const settings::Settings d;
    std::string notes;

    settings::Settings s = settings::Parse(settings::DefaultText(), d, notes);
    check(notes.empty() && s.enabled && s.log && !s.logMoves, "default text = defaults, no note" + notes);

    settings::Settings off = d;
    off.log = false;
    notes.clear();
    s = settings::Parse("log = yes\nlog_moves = 1\n", off, notes);
    check(!s.log && s.logMoves && notes.find("not a number") != std::string::npos,
          "not a number keeps the value in force:" + notes);

    notes.clear();
    s = settings::Parse("enabled = 7 ; comment\nLOG_MOVES = 0\n", d, notes);
    check(s.enabled && notes.find("outside 0-1, 1 used") != std::string::npos, "out of range clamped:" + notes);

    notes.clear();
    s = settings::Parse("ghost_count = 2\n", d, notes);
    check(notes.find("ghost_count: unknown key") != std::string::npos, "unknown key reported:" + notes);

    notes.clear();
    s = settings::Parse("", off, notes);
    check(s.log && notes.empty(), "a key missing from the file takes its default");

    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring path = std::wstring(tmp) + L"zanzo_settings_test.ini";
    DeleteFileW(path.c_str());
    std::string report;
    settings::Load(path, report);
    check(report.rfind("written with the defaults; read: on", 0) == 0, "missing file written: " + report);
    check(GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES, "the file exists");
    check(!settings::ReloadIfChanged(report), "unchanged file: not re-read");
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
    check(settings::ReloadIfChanged(report) && !settings::Current().enabled, "saved file re-read: " + report);
    {
        std::ofstream f(path.c_str(), std::ios::binary);
        f << "enabled = 0\r\n" << std::string(size_t{70} * 1024, ';');
    }
    settings::Load(path, report);
    check(report.find("over 64 KiB") != std::string::npos && settings::Current().enabled,
          "a file over 64 KiB is not read, the defaults are in force: " + report);
    DeleteFileW(path.c_str());

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
