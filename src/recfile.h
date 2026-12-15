#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

// J3 study: the file of a recording of both player structs (record = 1 in Zanzo.ini), to find offline where the game
// keeps what the evade rule needs (tools/find_fields.py): the defender's sidestep, the attacker's kind of attack, its
// outcome on the defender. TekkenBot finds them that way after a patch (the vault's research note on the detection,
// section 2): a short scene played in Practice, every byte of the players kept, then searched for the values they
// should take. Recorded once, searched as often as needed without playing again. Pure logic, no Windows and no game:
// its tests run on Linux too. The recorder that feeds it is src/recorder.*.
//
// The file, little-endian: a header of kHeaderSize bytes, then one record per game frame the tracker saw.
//   header: "ZANZOREC", version, span, the exe's stamp and image size, our offsets of the move, the move frame, the
//           frame counter and the input word (what the reader needs to know without guessing), 0s up to kHeaderSize.
//   frame:  "ZFRM", its number in the recording, milliseconds since the recording started, then for P1 and P2: the
//           player struct's address, how many of its kSpan bytes could be read, flags (kWhole), the poses of the
//           fighter's root component and body (12 doubles, NaN when not read), the number of runs, the runs.
//   run:    first word, number of words (u16 each), then the words (u32 each).
// A side's frame holds the words that differ from its frame before; from 0s on its first frame and when the side's
// player struct moved (kWhole). Runs at most kJoin unchanged words apart are joined: fewer run headers.
namespace zanzo::recfile {

constexpr uint32_t kSpan = 0x10000;  // bytes of each player struct (TekkenBot searched as far: attack start-up 0xB900)
constexpr uint32_t kWords = kSpan / 4;
constexpr uint32_t kVersion = 1;
constexpr size_t kHeaderSize = 64;
constexpr char kMagic[8] = {'Z', 'A', 'N', 'Z', 'O', 'R', 'E', 'C'};
constexpr uint32_t kFrameTag = 0x4D52465A;  // "ZFRM" in the file
constexpr uint32_t kWhole = 1;              // the side's runs are from 0s, not from its frame before
constexpr uint32_t kJoin = 2;               // unchanged words that do not split a run

// What the reader is told in the header.
struct Header {
    uint32_t exeStamp = 0, exeSize = 0;
    uint32_t move = 0, moveFrame = 0, frame = 0, input = 0;  // our offsets of these in the player struct
};
void WriteHeader(const Header& h, std::vector<uint8_t>& out);

// Where a component is in the world: location x, y, z (cm), rotation pitch, yaw, roll (degrees); NaN when not read.
struct Pose {
    double v[6];
    static Pose Unknown();
};

// One side at one frame, besides its words.
struct Side {
    uint64_t player = 0;    // address of the player struct
    uint32_t readable = 0;  // bytes of it that were copied (the words after them are 0)
    Pose root = Pose::Unknown(), body = Pose::Unknown();
};

// Turns frames into records. Each frame, the recorder writes each side's struct into Words(side), then calls Frame.
class Encoder {
   public:
    Encoder();
    // A side's kWords words for the next frame, as the frame before left them: the recorder writes them all.
    uint32_t* Words(int side) { return cur_[side].data(); }
    // Appends one frame of both sides to `out`.
    void Frame(uint32_t number, uint32_t ms, const Side sides[2], std::vector<uint8_t>& out);
    // The next frame of each side is written whole (a new file starts).
    void Restart() { whole_[0] = whole_[1] = true; }

   private:
    std::vector<uint32_t> cur_[2], prev_[2];
    uint64_t player_[2] = {};
    bool whole_[2] = {true, true};
};

}  // namespace zanzo::recfile
