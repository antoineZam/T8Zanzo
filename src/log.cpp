#include "log.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "format.h"
#include "logring.h"
#include "mem.h"

namespace zanzo {

namespace {

constexpr size_t kMaxLine = 4096;  // one line, its time and its end of line included

logring::Ring<size_t{256} * 1024> g_queue;  // the other threads' lines, for the writer
std::atomic<bool> g_on{false};
std::atomic<DWORD> g_writer{0};  // the thread that writes the file
std::wstring g_dir, g_stem;

// ---- writer thread only (and LogAtExit, once the others are gone) ----------------------------------------------
HANDLE g_file = INVALID_HANDLE_VALUE;
char g_out[size_t{64} * 1024];  // text on its way to the file, each '\n' written "\r\n" (a text file, as before)
size_t g_used = 0;
uint64_t g_written = 0;         // bytes in the file
uint64_t g_cap = kLogMaxBytes;  // a log stops there (LogInit's)

bool IsWriter() { return GetCurrentThreadId() == g_writer.load(std::memory_order_relaxed); }

// "2026-12-09T09:22:16.946Z " and the text, cut to fit, then '\n'. Its length.
size_t Format(char (&line)[kMaxLine], _Printf_format_string_ const char* fmt, va_list ap) ZANZO_PRINTF(2, 0);
size_t Format(char (&line)[kMaxLine], const char* fmt, va_list ap) {
    SYSTEMTIME t;
    GetSystemTime(&t);
    const int stamp = snprintf(line, sizeof line, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ ", t.wYear, t.wMonth, t.wDay,
                               t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    const size_t at = stamp > 0 ? static_cast<size_t>(stamp) : 0;
    const size_t room = sizeof line - at - 1;  // the text and its '\0', the '\n' kept aside
    const int text = vsnprintf(line + at, room, fmt, ap);
    const size_t n = at + (text <= 0 ? 0 : static_cast<size_t>(text) < room ? static_cast<size_t>(text) : room - 1);
    line[n] = '\n';
    return n + 1;
}

size_t FormatLine(char (&line)[kMaxLine], _Printf_format_string_ const char* fmt, ...) ZANZO_PRINTF(2, 3);
size_t FormatLine(char (&line)[kMaxLine], const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const size_t n = Format(line, fmt, ap);
    va_end(ap);
    return n;
}

void WriteOut() {
    if (!g_used) return;
    DWORD written;
    if (g_file != INVALID_HANDLE_VALUE) WriteFile(g_file, g_out, static_cast<DWORD>(g_used), &written, nullptr);
    g_written += g_used;
    g_used = 0;
    if (g_file == INVALID_HANDLE_VALUE || g_written < g_cap) return;
    // Full: a last line, then the log is off until a save of Zanzo.ini with log = 1 opens a new one.
    g_on = false;
    char line[kMaxLine];
    const size_t n = FormatLine(line,
                                "LOG %llu MiB reached: nothing more is written to this log (a save of Zanzo.ini "
                                "with log = 1 starts a new one, this one kept as .prev.log)",
                                Ull(g_cap >> 20));
    WriteFile(g_file, line, static_cast<DWORD>(n - 1), &written, nullptr);  // its '\n' as "\r\n"
    WriteFile(g_file, "\r\n", 2, &written, nullptr);
    CloseHandle(g_file);
    g_file = INVALID_HANDLE_VALUE;
}

// Text to the file, its ends of line as "\r\n".
void Put(const char* text, size_t n) {
    while (n) {
        if (sizeof g_out - g_used < 3) WriteOut();  // room for a byte, or for an end of line
        const char* end = static_cast<const char*>(memchr(text, '\n', n));
        const size_t piece = std::min(end ? static_cast<size_t>(end - text) : n, sizeof g_out - g_used - 2);
        memcpy(g_out + g_used, text, piece);
        g_used += piece;
        text += piece;
        n -= piece;
        if (n && *text == '\n') {
            g_out[g_used++] = '\r';
            g_out[g_used++] = '\n';
            ++text;
            --n;
        }
    }
}

void PutLine(_Printf_format_string_ const char* fmt, ...) ZANZO_PRINTF(1, 2);
void PutLine(const char* fmt, ...) {
    char line[kMaxLine];
    va_list ap;
    va_start(ap, fmt);
    const size_t n = Format(line, fmt, ap);
    va_end(ap);
    Put(line, n);
}

// The other threads' lines, then how many could not be queued.
void Drain() {
    g_queue.Drain(Put);
    if (const uint64_t dropped = g_queue.TakeDropped())
        PutLine(
            "LOG %llu line(s) of the game thread dropped: logged faster than the log is written (the queue holds "
            "%zu KiB)",
            Ull(dropped), decltype(g_queue)::kCapacity / 1024);
}

}  // namespace

const std::wstring& ModDir() { return g_dir; }
const std::wstring& ModStem() { return g_stem; }

void LogInit(const std::wstring& dir, const std::wstring& stem, uint64_t maxBytes) {
    g_dir = dir;
    g_stem = stem;
    g_cap = maxBytes;
    g_writer.store(GetCurrentThreadId(), std::memory_order_relaxed);
}

void LogInit(void* self) {
    const std::wstring p = ModulePath(self);
    const size_t slash = p.find_last_of(L"\\/");
    std::wstring stem = p.substr(slash + 1);
    const size_t dot = stem.find_last_of(L'.');
    if (dot != std::wstring::npos) stem.resize(dot);
    LogInit(p.substr(0, slash + 1), stem);
}

bool LogEnable(bool on) {
    if (!IsWriter() || on == (g_file != INVALID_HANDLE_VALUE)) return false;
    if (!on) {
        g_on = false;
        Drain();  // what was queued until now goes in before the file closes
        WriteOut();
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
        return false;
    }
    g_queue.Drain([](const char*, size_t) {});  // lines queued as the log went off: not this log's
    g_queue.TakeDropped();
    g_written = 0;
    const std::wstring log = g_dir + g_stem + L".log";
    const std::wstring prev = g_dir + g_stem + L".prev.log";
    MoveFileExW(log.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
    // Other programs can read it while the game runs, not write it.
    g_file = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                         nullptr);
    g_on = g_file != INVALID_HANDLE_VALUE;
    return g_on;
}

bool LogIsOn() { return g_on; }

void Log(const char* fmt, ...) {
    if (!g_on.load(std::memory_order_relaxed)) return;  // off: nothing formatted, nothing written
    char line[kMaxLine];
    va_list ap;
    va_start(ap, fmt);
    const size_t n = Format(line, fmt, ap);
    va_end(ap);
    if (!IsWriter()) {
        g_queue.Push(line, n);  // never waits: a line that does not fit is counted, and said at the next flush
        return;
    }
    Drain();  // the other threads' lines first: they came before this one
    Put(line, n);
    WriteOut();
}

void LogLong(const char* prefix, const std::string& text) {
    constexpr size_t kChunk = 3500;
    if (!LogIsOn()) return;
    for (size_t at = 0; at == 0 || at < text.size(); at += kChunk)
        Log("%s%s%.*s", prefix, at ? "(more) " : "", static_cast<int>(std::min(kChunk, text.size() - at)),
            text.data() + at);
}

void LogFlush() {
    if (!IsWriter() || g_file == INVALID_HANDLE_VALUE) return;
    Drain();
    WriteOut();
}

void LogAtExit() {
    if (g_file == INVALID_HANDLE_VALUE) return;
    g_queue.Drain(Put);  // copies and a WriteFile only: nothing that could wait for a lock of the threads gone
    WriteOut();
}

}  // namespace zanzo
