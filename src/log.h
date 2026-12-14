#pragma once
#include <windows.h>
#include <string>

namespace zanzo {

// Where the .asi is (no file is written yet).
void LogInit(HMODULE self);
// MishimaSparks.log next to the .asi, only while `log = 1` in MishimaSparks.ini: on opens <asi name>.log (the
// previous one is kept as <asi name>.prev.log); off closes it. True when it was just opened.
bool LogEnable(bool on);
bool LogIsOn();
// One line, prefixed with the UTC time as T8Mods.log does (2026-12-09T09:22:16.946Z). Nothing when the log is off.
void Log(const char* fmt, ...);

const std::wstring& ModDir();   // folder of the .asi, with its trailing backslash
const std::wstring& ModStem();  // file name of the .asi without its extension

}  // namespace zanzo
