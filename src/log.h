#pragma once
#include <sal.h>

#include <string>

// printf-style format strings checked against their arguments at compile time: by clang / GCC directly, by MSVC's
// code analysis (/analyze).
#if defined(__clang__) || defined(__GNUC__)
#define ZANZO_PRINTF(format_index, first_arg) __attribute__((format(printf, format_index, first_arg)))
#else
#define ZANZO_PRINTF(format_index, first_arg)
#endif

namespace zanzo {

// Where the .asi is (no file is written yet).
void LogInit(void* self);  // the .asi's module handle
// The log next to the .asi (<asi name>.log), only while the ini says so: on opens it (the previous one is kept as
// <asi name>.prev.log); off closes it. True when it was just opened.
bool LogEnable(bool on);
bool LogIsOn();
// One line, prefixed with the UTC time as T8Mods.log does (2026-12-09T09:22:16.946Z). Nothing when the log is off.
void Log(_Printf_format_string_ const char* fmt, ...) ZANZO_PRINTF(1, 2);

const std::wstring& ModDir();   // folder of the .asi, with its trailing backslash
const std::wstring& ModStem();  // file name of the .asi without its extension

}  // namespace zanzo
