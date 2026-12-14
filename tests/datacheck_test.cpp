// The player data check (safe mode on an unknown TEKKEN build): right data is judged good, data read at offsets
// that moved (a move frame that stays 0, or that does not follow the moves) is judged bad, too little is not judged.
#include <cstdio>
#include <cstring>

#include "../src/game.h"
#include "../src/track.h"

using namespace zanzo;

namespace {

struct FakePlayer {
    alignas(16) uint8_t mem[0x3000] = {};
    void Set(uint32_t frame, uint32_t move, uint32_t input, uint32_t moveFrame) {
        game::Offsets o;
        memcpy(mem + o.frame, &frame, 4);
        memcpy(mem + o.move, &move, 4);
        memcpy(mem + o.input, &input, 4);
        memcpy(mem + o.moveFrame, &moveFrame, 4);
    }
};

int g_fails = 0;
void Check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_fails += !ok;
}

// `frames` frames on both sides, a new move every `len` frames; the move frame is what `mf` makes of the frames
// spent in the move (1 on its first frame).
template <class F>
track::DataCheck Play(int frames, int len, F mf) {
    FakePlayer p1, p2;
    uintptr_t players[2] = {reinterpret_cast<uintptr_t>(p1.mem), reinterpret_cast<uintptr_t>(p2.mem)};
    game::Offsets o;
    track::Tracker t("TEST");
    t.SetLogMoves(false);
    for (int f = 1; f <= frames; ++f) {
        uint32_t move = 1000 + (f - 1) / len, inMove = static_cast<uint32_t>((f - 1) % len + 1);
        p1.Set(f, move, 0, mf(inMove, f));
        p2.Set(f, 32769, 0, mf(static_cast<uint32_t>(f), f));
        t.Sample(players, o);
    }
    return t.Check();
}

}  // namespace

int wmain() {
    auto right = [](uint32_t inMove, int) { return inMove; };
    track::DataCheck c = Play(1200, 20, right);
    printf("     right data: %s\n", track::Describe(c).c_str());
    Check(track::Judge(c) == track::DataVerdict::Good, "right data (frame +1, move frame 1 at each new move): good");
    Check(track::Judge(Play(200, 20, right)) == track::DataVerdict::NotYet, "a few seconds only: not judged yet");
    track::DataCheck zero = Play(1200, 20, [](uint32_t, int) { return 0u; });
    printf("     move frame always 0: %s\n", track::Describe(zero).c_str());
    Check(track::Judge(zero) == track::DataVerdict::Bad, "a move frame that stays 0 (offset moved onto padding): bad");
    track::DataCheck other = Play(1200, 20, [](uint32_t, int f) { return static_cast<uint32_t>(f * 7 % 50); });
    Check(track::Judge(other) == track::DataVerdict::Bad, "a move frame that does not follow the moves: bad");
    track::DataCheck late = Play(1200, 20, [](uint32_t inMove, int) { return inMove + 5; });
    Check(track::Judge(late) == track::DataVerdict::Bad, "a counter that does not start again at each move: bad");
    printf("%s\n", g_fails ? "FAILED" : "all ok");
    return g_fails ? 1 : 0;
}
