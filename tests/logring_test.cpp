// Checks the log's queue (src/logring.h): the lines pushed come out whole and in order, also where the buffer wraps;
// a full queue drops a line and counts it, and takes lines again once drained; a line longer than the buffer is
// dropped; threads pushing while one drains lose no line that is not counted, each line comes out whole (the drain
// never takes one still being copied) and each thread's lines keep its order. No Windows: runs on Linux too.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "../src/logring.h"
#include "testing.h"

using namespace zanzo;
using testing::Check;

namespace {

template <size_t N>
std::string DrainAll(logring::Ring<N>& q, size_t* bytes = nullptr) {
    std::string out;
    const size_t taken = q.Drain([&](const char* text, size_t n) { out.append(text, n); });
    if (bytes) *bytes = taken;
    return out;
}

template <size_t N>
bool PushText(logring::Ring<N>& q, const std::string& s) {
    return q.Push(s.data(), s.size());
}

int Run() {
    logring::Ring<256> q;  // 32 words: records of 8 + the line padded to 8
    size_t bytes = 1;
    Check(DrainAll(q, &bytes).empty() && bytes == 0, "an empty queue: nothing drained");
    Check(PushText(q, "one\n") && PushText(q, "two\n") && PushText(q, "") && PushText(q, "three\n"),
          "four lines pushed, one of them empty");
    const std::string got = DrainAll(q, &bytes);
    Check(got == "one\ntwo\nthree\n" && bytes == 16 + 16 + 8 + 16,
          "drained in order, the empty line taking 8 bytes: " + got);
    Check(DrainAll(q).empty(), "drained once only");

    // Lines of every length from 0 to 60, a thousand rounds: the records go round the buffer many times, their bytes
    // split where it wraps.
    bool whole = true;
    std::string sent, received;
    for (int round = 0; round < 1000; ++round) {
        for (int k = 0; k < 3; ++k) {
            std::string line(static_cast<size_t>((round * 7 + k * 13) % 61), 'a');
            for (size_t i = 0; i < line.size(); ++i) line[i] = static_cast<char>('a' + (round + k + i) % 26);
            if (!PushText(q, line)) whole = false;
            sent += line;
        }
        received += DrainAll(q);
    }
    Check(whole && received == sent, "3000 lines of 0 to 60 bytes through a 256-byte buffer: all, whole, in order");
    Check(q.TakeDropped() == 0, "none dropped");

    // Full: a line that does not fit is dropped and counted; drained, the queue takes lines again.
    const std::string line(24, 'x');  // a 32-byte record: 8 fit
    int pushed = 0;
    while (PushText(q, line)) ++pushed;
    Check(pushed == 8 && !PushText(q, line) && q.TakeDropped() == 2 && q.TakeDropped() == 0,
          "full after 8 records of 32 bytes: the next two dropped and counted, the count taken once");
    Check(DrainAll(q) == std::string(size_t{8} * 24, 'x') && PushText(q, line) && DrainAll(q) == line,
          "drained: the 8 lines, and room again");
    Check(!PushText(q, std::string(249, 'y')) && q.TakeDropped() == 1 && PushText(q, std::string(248, 'y')) &&
              DrainAll(q).size() == 248,
          "a line longer than the buffer (249 bytes + header) dropped; 248 bytes fit exactly");

    // A header no line can have (the buffer written over by a fault elsewhere): the drain takes nothing from there, it
    // reads nothing past the buffer; the pushes then drop and count.
    static_assert(std::is_standard_layout_v<logring::Ring<256>>);  // its words first
    logring::Ring<256> broken;
    Check(PushText(broken, "fine\n"), "a line pushed");
    const uint64_t impossible = (uint64_t{1} << 32) | 0xFFFFFF;           // whole, 16 MiB long
    memcpy(static_cast<void*>(&broken), &impossible, sizeof impossible);  // over the line's header
    Check(DrainAll(broken, &bytes).empty() && bytes == 0, "a record of 16 MiB in a 256-byte buffer: nothing drained");

    // Many threads pushing while one drains: every line is whole, each thread's lines come in its order, and every
    // line pushed comes out unless it was counted as dropped.
    static logring::Ring<4096> big;
    constexpr int kThreads = 4, kLines = 20000;
    std::atomic<bool> done{false};
    std::atomic<int> refused{0};
    std::vector<std::thread> pushers;
    pushers.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t)
        pushers.emplace_back([t, &refused] {
            char b[96];
            for (int i = 0; i < kLines; ++i) {
                const int n =
                    snprintf(b, sizeof b, "%d %d %.*s\n", t, i, i % 40, "........................................");
                if (!big.Push(b, static_cast<size_t>(n))) ++refused;
            }
        });
    std::string all;
    std::thread drainer([&] {
        while (!done.load()) big.Drain([&](const char* text, size_t n) { all.append(text, n); });
        big.Drain([&](const char* text, size_t n) { all.append(text, n); });
    });
    for (std::thread& p : pushers) p.join();
    done = true;
    drainer.join();
    int next[kThreads] = {}, lines = 0;
    bool ordered = true, intact = true;
    for (size_t at = 0; at < all.size();) {
        const size_t end = all.find('\n', at);
        if (end == std::string::npos) {
            intact = false;
            break;
        }
        const std::string one = all.substr(at, end - at);  // "thread line ....", as many dots as line % 40
        char* after = nullptr;
        const long t = strtol(one.c_str(), &after, 10);
        const bool spaced = *after == ' ';
        const long i = spaced ? strtol(after + 1, &after, 10) : -1;
        const size_t dots = spaced && *after == ' ' ? static_cast<size_t>(after + 1 - one.c_str()) : one.size() + 1;
        if (t < 0 || t >= kThreads || i < 0 || dots > one.size() || one.size() - dots != static_cast<size_t>(i % 40) ||
            one.find_first_not_of('.', dots) != std::string::npos) {
            intact = false;
            break;
        }
        if (i < next[t]) ordered = false;
        next[t] = i + 1;
        ++lines;
        at = end + 1;
    }
    const uint64_t dropped = big.TakeDropped();
    char said[160];
    snprintf(said, sizeof said, "%d lines received, %d refused, %llu counted as dropped", lines, refused.load(),
             static_cast<unsigned long long>(dropped));
    Check(intact && ordered && lines + refused.load() == kThreads * kLines &&
              dropped == static_cast<uint64_t>(refused.load()),
          std::string("4 threads x 20000 lines through a 4 KiB buffer drained meanwhile: whole, each thread's in its "
                      "order, none lost uncounted: ") +
              said);
    return testing::Verdict();
}

}  // namespace

#ifdef _WIN32
int wmain() { return Run(); }
#else
int main() { return Run(); }
#endif
