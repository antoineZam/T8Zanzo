#pragma once
#include <sal.h>

#include <cstdint>
#include <string>

// printf-style format strings checked against their arguments at compile time: by clang / GCC directly, by MSVC's
// code analysis (/analyze).
#if defined(__clang__) || defined(__GNUC__)
#define ZANZO_PRINTF(format_index, first_arg) __attribute__((format(printf, format_index, first_arg)))
#else
#define ZANZO_PRINTF(format_index, first_arg)
#endif

// Zanzo.log. One thread writes the file, the one that called LogInit (the watch thread); the lines of the others (the
// game thread) are queued in a fixed buffer (src/logring.h) and written by it: at its next line, or at LogFlush (every
// tenth of a second). A line from the game thread costs its formatting and a copy: no file, no lock, no allocation, no
// wait. A line is timestamped when it is logged, whoever writes it; each thread's lines keep their order. If the queue
// is full (256 KiB of lines not written yet: minutes of them at play's rate), a line is dropped, never waited for, and
// the next flush says how many were ("LOG n line(s) ... dropped"). On a crash, the lines still queued (a tenth of a
// second of them at most) are lost; at a normal exit they are written (LogAtExit).
namespace zanzo {

// A log stops at this size: a last line says so, and the log is off until a save of Zanzo.ini with log = 1 starts a
// new one (the full one kept as .prev.log).
constexpr uint64_t kLogMaxBytes = uint64_t{64} << 20;

// The writer thread, at load: the calling thread, and where the .asi is (no file is written yet).
void LogInit(void* self);  // the .asi's module handle
// For the tests: <dir><stem>.log, of maxBytes at most.
void LogInit(const std::wstring& dir, const std::wstring& stem, uint64_t maxBytes = kLogMaxBytes);
// Writer thread. The log next to the .asi (<asi name>.log), only while the ini says so: on opens it (the previous one
// is kept as <asi name>.prev.log); off writes what is queued and closes it. True when it was just opened.
bool LogEnable(bool on);
bool LogIsOn();
// One line, prefixed with the UTC time as T8Mods.log does (2026-12-09T09:22:16.946Z). Nothing when the log is off.
void Log(_Printf_format_string_ const char* fmt, ...) ZANZO_PRINTF(1, 2);
// A text longer than a line holds, in lines of 3,500 characters at most, each with the prefix, "(more) " after it from
// the second on; one line for an empty text.
void LogLong(const char* prefix, const std::string& text);
// Writer thread: the lines the other threads queued, into the file.
void LogFlush();
// From DllMain when the process exits (the other threads are gone): the lines still queued, into the file.
void LogAtExit();

const std::wstring& ModDir();   // folder of the .asi, with its trailing backslash
const std::wstring& ModStem();  // file name of the .asi without its extension

}  // namespace zanzo
