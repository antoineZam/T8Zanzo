#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

// The lines the other threads give the log (src/log.*), queued for the one thread that writes the file: a buffer of a
// fixed size, made once, that never allocates, never locks and never waits. Any thread may push: a push takes its
// place with a compare-and-swap, so the lines keep the order they took their places in (a thread's lines stay in its
// order). One thread drains. A line that does not fit is dropped and counted: a push never waits for the drain. Pure
// logic, no Windows: its tests run on Linux too.
//
// Each line is a record: an 8-byte header (its length, with the bit that says it is whole), then its bytes, padded to
// 8. A push reserves the record's place, copies the line, then writes the header (release): the drain reads the
// header first (acquire), so it never takes a line still being copied, and stops there until it is whole. The drain
// zeroes what it took before giving the place back, so a header not yet written reads 0.
namespace zanzo::logring {

template <size_t Bytes>
class Ring {
    static_assert(Bytes >= 64 && (Bytes & (Bytes - 1)) == 0, "a power of two");
    static_assert(std::atomic_ref<uint64_t>::is_always_lock_free);

   public:
    static constexpr size_t kCapacity = Bytes;

    // Copies the line's n bytes in; false if it does not fit now (counted: TakeDropped).
    bool Push(const char* text, size_t n) {
        const uint64_t size = RecordSize(n);
        uint64_t at = head_.load(std::memory_order_relaxed);
        do {
            if (size > Bytes || at + size - tail_.load(std::memory_order_acquire) > Bytes) {
                dropped_.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        } while (!head_.compare_exchange_weak(at, at + size, std::memory_order_relaxed));
        CopyIn(at + kHeader, text, n);
        Header(at).store(kWhole | n, std::memory_order_release);
        return true;
    }

    // The drainer only: the lines pushed so far, in order, each given to sink(bytes, size) in one piece or two (where
    // the buffer wraps), as far as they are whole: a line still being copied stops the drain, it and the lines after it
    // come at the next one. The bytes taken.
    template <class Sink>
    size_t Drain(Sink&& sink) {
        const uint64_t from = tail_.load(std::memory_order_relaxed);  // only the drainer moves it
        uint64_t at = from;
        for (;;) {
            const uint64_t header = Header(at).load(std::memory_order_acquire);
            const size_t n = static_cast<size_t>(header & kLength);
            // A line not whole yet: next time. A length no line can have (the buffer corrupted by a fault elsewhere):
            // nothing more taken, rather than a read past the buffer; the pushes then drop and count their lines.
            if (!(header & kWhole) || n > Bytes - kHeader) break;
            const size_t i = Index(at + kHeader), first = std::min(n, Bytes - i);
            const char* bytes = reinterpret_cast<const char*>(words_);
            if (first) sink(bytes + i, first);
            if (n > first) sink(bytes, n - first);
            const uint64_t size = RecordSize(n);
            Header(at).store(0, std::memory_order_relaxed);
            Zero(at + kHeader, static_cast<size_t>(size - kHeader));
            at += size;
            tail_.store(at, std::memory_order_release);  // the place is free for the pushes again
        }
        return static_cast<size_t>(at - from);
    }

    // The lines dropped since the last call (the buffer was full, or a line longer than it).
    uint64_t TakeDropped() { return dropped_.exchange(0, std::memory_order_relaxed); }

   private:
    static constexpr uint64_t kHeader = 8, kWhole = uint64_t{1} << 32, kLength = kWhole - 1;

    static constexpr uint64_t RecordSize(size_t n) { return kHeader + ((uint64_t{n} + 7) & ~uint64_t{7}); }
    static constexpr size_t Index(uint64_t at) { return static_cast<size_t>(at & (Bytes - 1)); }
    std::atomic_ref<uint64_t> Header(uint64_t at) { return std::atomic_ref<uint64_t>(words_[Index(at) / 8]); }

    void CopyIn(uint64_t at, const char* text, size_t n) {
        char* bytes = reinterpret_cast<char*>(words_);
        const size_t i = Index(at), first = std::min(n, Bytes - i);
        memcpy(bytes + i, text, first);
        memcpy(bytes, text + first, n - first);
    }
    void Zero(uint64_t at, size_t n) {
        char* bytes = reinterpret_cast<char*>(words_);
        const size_t i = Index(at), first = std::min(n, Bytes - i);
        memset(bytes + i, 0, first);
        memset(bytes, 0, n - first);
    }

    // No padding between the counters: a push reads tail_ anyway, a few lines a second.
    uint64_t words_[Bytes / 8] = {};
    std::atomic<uint64_t> head_{0};  // bytes reserved by the pushes, from the start
    std::atomic<uint64_t> tail_{0};  // bytes taken by the drain, from the start
    std::atomic<uint64_t> dropped_{0};
};

}  // namespace zanzo::logring
