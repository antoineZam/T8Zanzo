#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

// Whether an attack whiffed because the defender sidestepped it: the rule of the design (C1 to C6, the "just" tier).
// Pure logic, no Windows and no game: it is fed, frame by frame, what the player data says of the attacker A and the
// defender D, and gives a verdict once A's active window is over. Its tests run outside the game, on Linux too. What
// it is fed is what J3 reads in the player data (see the vault note on the detection research): the move and its
// frame, the move's active window, the attack's kind, how it tracks, whether D sidesteps, whether it touched D, and
// where both stand. The thresholds come from J3's measurements.
namespace zanzo::evade {

// The attacker's move, as the player data classes it.
enum class Attack : uint8_t { None, High, Mid, Low, SpecialMid, Unblockable, Throw };
// How the move follows its target: homing moves catch a sidestep, so they never count.
enum class Tracking : uint8_t { Unknown, Linear, Homing };
// What the defender's legs are doing: a sidestep, or the sidewalk that may follow it.
enum class Step : uint8_t { None, Sidestep, Sidewalk };
// What the attack did to the defender (the defender's hit outcome).
enum class Contact : uint8_t { None, Blocked, Hit };

// The player data's own values for those, as TekkenBot (TEKKEN 8 fork) documents them: to be confirmed on this build
// in J3. A value it does not know gives the careful answer (no attack, unknown tracking, no step, a contact).
Attack AttackOf(uint32_t attackType);        // attack_type of the attacker
Tracking TrackingOf(uint32_t complexState);  // complex_move_state of the attacker
Step StepOf(uint32_t complexState);          // complex_move_state of the defender
Contact ContactOf(uint32_t hitOutcome);      // hit_outcome of the defender
// What those are called in the log: "high", "special mid", "sidestep", "homing", "blocked"...
const char* Name(Attack a);
const char* Name(Tracking t);
const char* Name(Step s);
const char* Name(Contact c);

// When a fighter's step began, fed frame by frame: a sidestep held, the sidewalk after it, a sidestep again are one
// step as long as no frame without one comes between them (seen in game: 15 for ~40 frames, 15 then 28 then 15). What
// starts an echo of the fighter (src/ghosts.*), and how long before an attack's first active frame a step began
// (Judge).
class StepWatch {
   public:
    // The fighter's step at `frame`, counted by the caller. True if a step starts there, that is, if the frame fed
    // before had none. A frame counter that goes back (a rollback, or the counter starting again at 1, also seen in
    // Practice) may be fed as it comes, with no Rewind (the echo does): a step still going on then does not start
    // again, but Since() may then be later than the frame fed.
    bool Feed(Step step, uint64_t frame);
    // The frames after `frame` are undone (a rollback): a step that began in them is forgotten.
    void Rewind(uint64_t frame);
    // The frame the current step began at; none when the fighter is not stepping.
    std::optional<uint64_t> Since() const { return since_; }

   private:
    std::optional<uint64_t> since_;
};

// One fighter at one game frame.
struct Fighter {
    uint32_t move = 0;                        // move id
    uint32_t moveFrame = 0;                   // frame of that move, 1 for its first
    uint32_t activeStart = 0, activeEnd = 0;  // the move's active window, in frames of the move (0: no hitbox)
    Attack attack = Attack::None;
    Tracking tracking = Tracking::Unknown;  // read during the start-up: one frame saying homing is enough
    Step step = Step::None;
    Contact contact = Contact::None;
    uint32_t simpleState = 0;  // the player data's (3 standing, 20 rolling aside on the ground): shown, not judged
    float x = 0, y = 0;        // where it stands on the floor, in cm (Unreal's world x and y)
    float yaw = 0;             // where it faces, in degrees from +x toward +y (Unreal's yaw)
    bool facingKnown = false;  // yaw was read; without it the attack's axis is the line A-D when the move starts
};

// A to D on the floor, in cm (C5).
float Distance(const Fighter& a, const Fighter& d);
// How far D is off the direction A faces, in degrees from 0 to 180 (C6); 0 when A's facing is not known, or when D
// stands where A does.
float AngleOff(const Fighter& a, const Fighter& d);

// The thresholds, the defaults of Zanzo.ini's evade_ keys: measured in Practice on 2026-12-16 (Reina against Reina,
// the dummy replaying 1,2; the vault's note on the gradual plan, steps 4 and 5). Precision before recall: an evade
// that is not sure is none.
struct Rules {
    // C5: D farther than this at the first active frame (cm) may have been out of the move's range: no evade (0: any
    // distance). Reina's jab hit up to 110 cm and was blocked at 122; the evades were at 71 to 91 cm.
    float maxDistance = 130;
    // C6: D at most this far off A's facing when the move starts (degrees). A move turns toward D during its start-up,
    // so it may start well off D: jabs that hit or were blocked started up to 25 and 26.6 degrees off. The 2nd hit of
    // a string after an evade starts 42.8 and 53.9 degrees off (D is where the 1st hit's step took it): not in line.
    float startAngle = 30;
    // C6: D at least this far off A's facing at the first active frame (degrees). With D stepping and no contact:
    // 38 to 73 degrees, but 7.7 and 19.9 once each (moves that missed D in line, at 92 and 129 cm). The angle alone
    // does not tell an evade from a hit (hits while stepping went up to 39 degrees): C3 does.
    float evadeAngle = 25;
    // The step began at most this many frames before the first active frame: "just" (the evades of a jab: 2 to 15
    // frames, mostly 6 to 10; to be set with the just tier, step 7).
    uint32_t justWindow = 6;
};

// Why: an evade, or the first condition that failed.
enum class Reason : uint8_t {
    Evaded,
    Throw,        // C1: a throw (homing in TEKKEN 8)
    Homing,       // C1: the move follows D
    Hit,          // C3: it touched D
    Blocked,      // C3: D blocked it
    NotStepping,  // C4: D was not sidestepping at the first active frame
    OutOfRange,   // C5
    NotInLine,    // C6: D was already off the axis when the move started
    StillInLine,  // C6: D was still on the axis at the first active frame
};
constexpr int kReasons = static_cast<int>(Reason::StillInLine) + 1;  // how many: the last one above, plus one
const char* Name(Reason r);

struct Verdict {
    Reason reason = Reason::Evaded;
    bool just = false;  // an evade whose step began at most Rules::justWindow frames before the first active frame
    uint32_t move = 0, activeStart = 0, activeEnd = 0;
    float distance = 0;                         // A-D at the first active frame
    float angleAtStart = 0, angleAtActive = 0;  // D off A's axis, in degrees
    int stepLead = -1;                          // frames from D's step start to the first active frame; -1: no step
    // Frames from the first active frame to the verdict's: the window's frames after its first, then the frame after
    // the window (D's contact for the last active frame is seen there for sure, see Judge).
    uint32_t waited = 0;
    Fighter defender;  // D at the first active frame
};
// "EVADE P2 vs P1 move 1552 active 10-10: distance 71, angle 2.5 -> 42.8, step 8 frames before -> evaded | P1 in move
// 2264: sidestep, simple 1", or "NO_EVADE ...: hit | ...": the verdict on the `attacker`'s move against the
// `defender`, and what the defender was doing at the move's first active frame (its move, its step, its simple state,
// its own attack: an attack that starts by stepping aside, Reina's 1630, shows "sidestep, simple 1, attack mid").
std::string Describe(const Verdict& v, const char* attacker, const char* defender);

// One direction of the match: A attacking D (two of them for a match). Feed it every game frame, in order.
class Judge {
   public:
    explicit Judge(const Rules& rules = {}) noexcept : rules_(rules) {}
    void SetRules(const Rules& rules) { rules_ = rules; }

    // A and D at this frame. A verdict on the frame A's active window is over (its move went past the window, or
    // changed after the window began); nothing otherwise, and nothing for a move that is not an attack, that ends
    // before its first active frame, or that is first seen past it (its start was missed: nothing to judge C6 by;
    // also the end of a move a rollback plays again after the move that followed it was undone). That frame, the one
    // after the last active frame, is the first where no contact can still come: D's reading of a frame mostly shows
    // a contact of A's frame (in the logs of Practice on 2026-12-16, 465 of the 474 new contacts by attacks of 1 to 3
    // active frames), but 9 times only the frame after, with D's reaction (D read at its pass before A's frame touched
    // it; P1 the defender 7 times, P2 twice). An EVADE given on the last active frame could have been one of those.
    std::optional<Verdict> Feed(const Fighter& a, const Fighter& d);
    // A rollback of `frames` frames: the frames to come replay them. What was seen in the frames undone is forgotten
    // (the move's start, its first active frame, a contact, D's step, a verdict); what came before them stays. The
    // latest verdict, if it was given in the frames undone: it is withdrawn (its ghost goes, it is not counted), the
    // replay decides again. (Two verdicts in the frames undone would take two moves judged within as many frames: a
    // rollback lasts 1 to 4 frames online.)
    std::optional<Verdict> Rewind(uint32_t frames);
    // Whether an EVADE may still come: A's active window began with D stepping, and as things stand at the frame fed
    // last it would be one (a contact may still come before the window ends; nothing else changes once it began). D's
    // afterimage waits for it: in Practice on 2026-12-16, 7 of 75 evades were given on the frame D left its step (a jab
    // or a walk out of it), or the frame after.
    bool Pending() const { return at_.on && at_.active && !at_.decided && Why() == Reason::Evaded; }

   private:
    struct Attempt {
        bool on = false, active = false, decided = false;  // active: its first active frame was seen
        bool homing = false;                               // a frame of its start-up said it homes in
        uint32_t move = 0, lastFrame = 0;
        uint64_t openedAt = 0, activatedAt = 0, contactAt = 0;  // when, in frames fed
        Fighter startA, startD;
        Verdict v;
        Contact contact = Contact::None;
    };
    // The verdict on the attempt, were its window over now.
    Reason Why() const;
    // Where the hitboxes go from A at `a`, and D at `d`: their distance and D's angle off that axis (C5, C6).
    std::pair<float, float> Aim(const Fighter& a, const Fighter& d) const;
    std::optional<Verdict> Close();
    void Open(const Fighter& a, const Fighter& d);
    void Activate(const Fighter& a, const Fighter& d);
    void Touch(const Fighter& d);  // D's contact at this frame, a hit winning over a block

    Rules rules_;
    Attempt at_;
    std::optional<Verdict> given_;  // the latest verdict, given when givenAt_ frames were fed: a rollback withdraws it
    uint64_t givenAt_ = 0;
    uint64_t frames_ = 0;  // frames fed
    StepWatch step_;       // when D's current step began, in frames fed
};

}  // namespace zanzo::evade
