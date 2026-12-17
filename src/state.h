#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "evade.h"
#include "track.h"

// What the player data says of a fighter at one frame, for the evade rule (src/evade.*): the fields TekkenBot reads
// (TEKKEN 8 fork, offsets of October 2024) found again on this build in the first recording (2026-12-15, Practice,
// Reina against Reina, record = 1 and tools/find_fields.py), and the active window of the move being played, read
// where TKMovesets documents this build (MOVE_REC_SHIFT found it at +0 the same evening), and where the fighter stands
// and faces, found in the same recording. Measured values in the comments; the vault's note on the gradual plan of the
// detection has the details.
namespace zanzo::state {

// Build 26651490 (v3.03.02). TekkenBot's offsets moved by 0x20 to 0x48: fields were added before them since its build.
constexpr uint32_t kAttackType = 0x511;   // u32 at an odd byte: 0xA00005 high, 0x800002 mid, 0x200001 low, 0x60000A a
                                          // throw that took, 0xC00000 at rest; a throw tried is high (TekkenBot 0x4F1)
constexpr uint32_t kHitOutcome = 0x634;   // on the defender, for the whole reaction, 0 otherwise. Seen in game: 12 hit
                                          // standing, 10 counter hit standing (hit during its own move), 1 blocked
                                          // standing, 3 juggle, 4 screw, 9 and 16 (TekkenBot 0x5F0; 2 not seen yet)
constexpr uint32_t kSimpleState = 0x688;  // 3 or 1 standing, 2 blocking, 7 / 6 / 5 crouching, 25 airborne, 12 down,
                                          // 14 juggled, 20 rolling aside on the ground (TekkenBot 0x640)
constexpr uint32_t kStun = 0x68C;         // 0x100 getting hit or blocking (TekkenBot's 0x01000100 for a block is not
                                          // what this build shows: the hit outcome tells them apart) (TekkenBot 0x644)
// The complex state: 15 sidestep, 28 sidewalk, 16 recovering (the first frames of a step up, the end of a step), 11
// blocking, 12 walking, never 15 crouching or in a jump. 15 also comes with a side roll on the ground (simple state 20:
// the dummy's moves 436, 440, 449) and with an attack that starts by stepping aside (Reina's 1630, a mid), seen in game
// on 2026-12-16. For a move, how it tracks: 1 homing (a throw), 3 5 7 then 10 (TekkenBot 0x68C).
constexpr uint32_t kComplexState = 0x6D4;
constexpr uint32_t kCurrentMove = 0x3E0;   // the move record being played (TKMovesets); a defender's reaction is a
                                           // record of the attacker's moveset
constexpr uint32_t kActiveWindow = 0x158;  // in a move record: first and last active frames (0, 0: no hitbox)

// Where the fighter stands and faces, in the game's own frame: found on 2026-12-16 in the first recording
// (tools/find_fields.py, against the root component's location and the other side's direction). The position is the
// root's location (cm, Unreal's world) in mm with its axes turned (-y, z, x), at the same frame: 0.007 cm apart on
// average for P1 over 2,602 frames, up to 20 cm in some hit reactions and on the ground. The facing is in radians,
// minus Unreal's yaw: the axis the fighter's moves go along. Seen in the recording: it is the other side's direction
// while walking, turns toward it during an attack's start-up (Reina's jab: 1.5 degrees a frame, then fixed from its
// state 10, the end of the start-up), and holds while the fighter stands or is hit (the dummy kept 180 degrees while
// P1 went all around it). Not the axis of a move: 0x370, a yaw at most 30 degrees off the facing that turns toward the
// other side even then (the head's?), and 0x374, the other side's direction (u16, 65,536 a turn).
constexpr uint32_t kPosition = 0x270;  // 3 floats
constexpr uint32_t kFacing = 0x190;    // a float
constexpr float kUnitsPerCm = 10;

// Where a fighter stands and faces, as its player struct holds them (ForRule turns them into the rule's frame).
struct Place {
    float position[3] = {};  // kPosition
    float facing = 0;        // kFacing
    bool operator==(const Place&) const = default;
};

// The raw values of the fighter whose player struct is at `player`, at one frame: the frame counter, move and move
// frame as the tracker read them, the rest read here.
struct Fighter {
    uintptr_t player = 0;
    uint32_t frame = 0, move = 0, moveFrame = 0;
    uint32_t attackType = 0, hitOutcome = 0, simpleState = 0, stun = 0, complexState = 0;
    uint32_t activeStart = 0, activeEnd = 0;
    Place place;
    bool operator==(const Fighter&) const = default;
};
// Both sides at one frame: a side with a new frame, or nothing.
using Sides = std::array<std::optional<Fighter>, 2>;

// Game thread, after the tracker saw a new frame: the sides it saw a new frame of, read once for every reader of the
// frame (the echo's trigger, the STATE lines). Nothing for a side whose fields cannot be read; the window is 0-0 if
// only the move record cannot.
Sides Read(const uintptr_t players[2], const track::Tracker& tracker);

// Each side's latest reading, however many passes of the hook ago: what a reader that compares both sides takes for the
// side without a new frame at this pass. The tracker sees each side's new frame at its own pass (seen in game on
// 2026-12-16: the dummy had no new frame at the pass where 94 of P1's 97 moves started), so comparing only the sides
// read at the same pass left the other side out. A side whose player struct changed (a new match, round or fighter) is
// forgotten until it is read again: never compared with a fighter that is not there any more.
class Latest {
   public:
    // Game thread, after Read at each pass: the sides read now replace theirs. `time`: when the pass began, on the
    // caller's clock (QueryPerformanceCounter in the mod).
    void Update(const uintptr_t players[2], const Sides& now, uint64_t time);
    const std::optional<Fighter>& operator[](int side) const { return sides_[side]; }
    // When the pass of the last Update began, and the pass a side's latest reading came at: a reader comparing both
    // sides at the second one's pass waited Time() - At(side) for the first.
    uint64_t Time() const { return time_; }
    uint64_t At(int side) const { return at_[side]; }
    // Whether both sides showed a new frame since the pass that last paired them: true once a game frame, at the pass
    // of the side whose new frame comes second, when both latest readings are of the same game frame (what a reader
    // comparing them frame by frame takes, as the evade rule does). The frame counters cannot pair them: they are not
    // one clock (in Practice on 2026-12-16, P1's started again at 1 twenty times while P2's went on). In the first
    // recording, both new frames came at the same pass (2,552 of 2,603 frames) or P1's one pass before P2's (25),
    // never one side's twice before the other's: should that happen (the other side unreadable for a while), its
    // first new frame is not paired.
    bool Paired() const { return paired_; }

   private:
    Sides sides_;
    bool waiting_[2] = {};  // a new frame since the last pair
    bool paired_ = false;
    uint64_t time_ = 0, at_[2] = {};
};
// Whether two frames differ in more than the frame counter, the move frame and the place (what a STATE line is
// written for).
bool Changed(const Fighter& before, const Fighter& now);
// The frame as the evade rule takes it: what its values mean, where the fighter stands (cm) and faces (degrees) in
// Unreal's world.
evade::Fighter ForRule(const Fighter& f);
// Whether `now` is the first frame of its move at or past the move's first active frame (where C5 and C6 are measured),
// `before` being the side's frame before: once a move, even if its move frame stays there (hit stop) or goes back
// within the window (a rollback); a frame missed before it does not hide it.
bool FirstActive(const Fighter& before, const Fighter& now);
// "move 1552@1 active 10-10 | attack high | state 5 (linear) | outcome 0 (none) | simple 3 | stun 0": the raw values
// with what the evade rule makes of them.
std::string Describe(const Fighter& f);
// "at -158.8 610.4 cm facing 24.3 deg | P2 116 cm away, 16.9 deg off P1's facing (P1 7.4 off P2's)": where side `s`
// stands and faces in Unreal's world and, with the other side's latest reading, what C5 and C6 measure between them.
std::string Where(int s, const Fighter& f, const std::optional<Fighter>& other);

// Game thread, after Read and Latest::Update: with log_state on, a STATE line per side with a new frame when its values
// change and at the first active frame of its move, the other side as `latest` has it.
void OnFrame(const Sides& now, const Latest& latest);

}  // namespace zanzo::state
