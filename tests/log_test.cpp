// Checks Zanzo.log (src/log.*), in %TEMP%: a line of the writer thread is in the file at once; another thread's lines
// are queued, then written before the writer's next line or at LogFlush, in their order, each with its time and a
// "\r\n" end; when the queue is full, the lines that do not fit are dropped and the next flush says how many; switched
// off, the log writes what was queued before closing; switched on again, the last log is kept as .prev.log; LogAtExit
// writes what is queued; only the writer thread opens the file.
#include <windows.h>

#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "../src/log.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

std::string ReadAll(const std::wstring& path) {
    HANDLE h =
        CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    std::string out;
    char b[65536];
    DWORD n = 0;
    while (ReadFile(h, b, sizeof b, &n, nullptr) && n) out.append(b, n);
    CloseHandle(h);
    return out;
}

// The file's lines without their time; "BAD" for a line without one or with a bare '\n'.
std::vector<std::string> Texts(const std::string& file) {
    std::vector<std::string> out;
    for (size_t at = 0; at < file.size();) {
        const size_t end = file.find("\r\n", at);
        const std::string line = file.substr(at, end == std::string::npos ? std::string::npos : end - at);
        const char* shape = "dddd-dd-ddTdd:dd:dd.dddZ ";  // d: a digit
        bool timed = line.size() >= 25;
        for (size_t i = 0; timed && shape[i]; ++i)
            timed = shape[i] == 'd' ? line[i] >= '0' && line[i] <= '9' : line[i] == shape[i];
        out.push_back(end == std::string::npos || !timed || line.find('\n') != std::string::npos ? "BAD"
                                                                                                 : line.substr(25));
        at = end == std::string::npos ? file.size() : end + 2;
    }
    return out;
}

std::string Last(const std::vector<std::string>& lines) { return lines.empty() ? "" : lines.back(); }

void FromAnotherThread(void (*work)()) { std::thread(work).join(); }

}  // namespace

int wmain() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring dir = tmp, stem = L"zanzo_log_test";
    const std::wstring path = dir + stem + L".log", prev = dir + stem + L".prev.log";
    DeleteFileW(path.c_str());
    DeleteFileW(prev.c_str());
    LogInit(dir, stem);

    bool opened = true;
    std::thread([&opened] { opened = LogEnable(true); }).join();
    Check(!opened && !LogIsOn(), "a thread that is not the writer cannot open the log");
    Check(LogEnable(true) && LogIsOn(), "switched on by the writer thread: the file is opened");
    Log("writer %d", 1);
    Check(Texts(ReadAll(path)) == std::vector<std::string>{"writer 1"},
          "a line of the writer thread: in the file at once");
    FromAnotherThread([] {
        Log("other %d", 1);
        Log("other %d", 2);
    });
    Check(Texts(ReadAll(path)) == std::vector<std::string>{"writer 1"}, "another thread's lines: queued, not written");
    Log("writer %d", 2);
    Check(Texts(ReadAll(path)) == std::vector<std::string>{"writer 1", "other 1", "other 2", "writer 2"},
          "written before the writer's next line, in order");
    FromAnotherThread([] { Log("other %d", 3); });
    LogFlush();
    Check(Last(Texts(ReadAll(path))) == "other 3", "LogFlush writes them");
    Log("a line\nin two");
    const std::vector<std::string> split = Texts(ReadAll(path));
    Check(split.size() == 7 && split[5] == "a line" && split[6] == "BAD",
          "a '\\n' in a line ends it with \"\\r\\n\", as the text file did before (the rest has no time)");

    LogLong("LONG ", std::string(8000, 'x'));
    LogLong("EMPTY ", "");
    const std::vector<std::string> longs = Texts(ReadAll(path));
    const size_t n = longs.size();
    Check(n >= 4 && longs[n - 4] == "LONG " + std::string(3500, 'x') &&
              longs[n - 3] == "LONG (more) " + std::string(3500, 'x') &&
              longs[n - 2] == "LONG (more) " + std::string(1000, 'x') && longs[n - 1] == "EMPTY ",
          "a long text in lines of 3,500 characters, \"(more) \" from the second; an empty one in one line");

    // Full: 2000 lines of ~240 bytes from another thread, more than the queue's 256 KiB. In a new log.
    LogEnable(false);
    LogEnable(true);
    FromAnotherThread([] {
        const std::string filler(200, 'z');
        for (int i = 0; i < 2000; ++i) Log("filler %04d %s", i, filler.c_str());
    });
    LogFlush();
    const std::vector<std::string> full = Texts(ReadAll(path));
    int kept = 0;
    bool ordered = true;
    for (const std::string& t : full)
        if (t.rfind("filler ", 0) == 0) {
            char want[16];
            snprintf(want, sizeof want, "filler %04d ", kept++);
            ordered = ordered && t.rfind(want, 0) == 0;
        }
    char said[200];
    snprintf(
        said, sizeof said,
        "LOG %d line(s) of the game thread dropped: logged faster than the log is written (the queue holds 256 KiB)",
        2000 - kept);
    Check(kept > 500 && kept < 2000 && ordered && Last(full) == said,
          "a full queue: the first " + std::to_string(kept) + " lines kept in order, then: " + Last(full));
    FromAnotherThread([] { Log("after %d", 1); });
    LogFlush();
    Check(Last(Texts(ReadAll(path))) == "after 1", "drained, the queue takes lines again (no second LOG line)");

    // Off, then on again.
    FromAnotherThread([] { Log("other %d", 4); });
    Check(!LogEnable(false) && !LogIsOn(), "switched off");
    Check(Last(Texts(ReadAll(path))) == "other 4", "what was queued is written before the file closes");
    Log("not written");
    FromAnotherThread([] { Log("not queued"); });
    Check(LogEnable(true), "switched on again");
    Log("again");
    Check(Texts(ReadAll(path)) == std::vector<std::string>{"again"} && Last(Texts(ReadAll(prev))) == "other 4",
          "a new log, the last one kept as .prev.log; nothing logged while off");

    FromAnotherThread([] { Log("at exit"); });
    LogAtExit();
    Check(Last(Texts(ReadAll(path))) == "at exit", "LogAtExit writes what is queued");

    // At its size cap (1 MiB here, 64 MiB in the mod), a log says so in a last line and stops; opened again, a new
    // one starts and the full one is kept as .prev.log.
    LogEnable(false);
    LogInit(dir, stem, uint64_t{1} << 20);
    LogEnable(true);
    const std::string kilo(1000, 'k');
    int lines = 0;
    for (; lines < 2000 && LogIsOn(); ++lines) Log("big %04d %s", lines, kilo.c_str());
    const std::string capped = ReadAll(path);
    const std::string lastLine =
        "LOG 1 MiB reached: nothing more is written to this log (a save of Zanzo.ini with log = 1 starts a new one, "
        "this one kept as .prev.log)";
    Check(!LogIsOn() && lines > 1000 && lines < 1100 && Last(Texts(capped)) == lastLine &&
              capped.size() >= (1U << 20) && capped.size() < (1U << 20) + 2 * 4096,
          "at its cap: " + std::to_string(lines) + " lines, " + std::to_string(capped.size()) +
              " bytes, then the last line and off: " + Last(Texts(capped)));
    Log("not written");
    FromAnotherThread([] { Log("not queued"); });
    Check(ReadAll(path) == capped, "nothing more written after it");
    Check(LogEnable(true) && Texts(ReadAll(path)).empty() && Last(Texts(ReadAll(prev))) == lastLine,
          "opened again: a new log, the full one kept as .prev.log");
    LogInit(dir, stem);

    LogEnable(false);
    DeleteFileW(path.c_str());
    DeleteFileW(prev.c_str());
    return testing::Verdict();
}
