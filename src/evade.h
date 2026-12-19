#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

// Whether an attack whiffed because the defender sidestepped it: the rule of the design (C1 to C6, the "just" tier),
// as the user set it on 2026-12-18 (an attack that whiffs while D steps is an evade: no C6 for the verdict). Pure
// logic, no Windows and no game: it is fed, frame by frame, what the player data says of the attacker A and the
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
    // C6, the anticipated verdict's only (Anticipation: where no contact can be known yet, the line stands for it; the
    // verdict, which knows the contact, has no C6 since the user's choice of 2026-12-18: a step going on when the
    // attack starts is enough). D at most this far off A's facing when the move starts (degrees). A move turns toward D
    // during its start-up, so it may start well off D: jabs that hit or were blocked started up to 25 and 26.6
    // degrees off. Kept for the anticipated verdict on the logs of 2026-12-16 to 18: of its EVADEs that only this
    // refuses, 77% whiffed (91 of 118; of the others, 81%), 45% on 2026-12-18 (9 of 20; of the others, 66%): shown at
    // the verdict instead, 3 frames later.
    float startAngle = 30;
    // C6, the anticipated verdict's only: D at least this far off A's facing at the first active frame (degrees). With
    // D stepping and no contact: 38 to 73 degrees, but 7.7 and 19.9 once each (moves that missed D in line, at 92 and
    // 129 cm). The angle alone does not tell an evade from a hit (hits while stepping went up to 39 degrees): C3 does.
    float evadeAngle = 25;
    // The step began at most this many frames before the first active frame: "just" (the evades of a jab: 2 to 15
    // frames, mostly 6 to 10; to be set with the just tier, step 7).
    uint32_t justWindow = 6;
    // The anticipated verdict (Anticipation) is given this many frames before the first active frame (0: none): 5,
    // the user's choice of 2026-12-19 (2 before, the user's choice of 2026-12-17, 3 frames before a jab's verdict).
    uint32_t ahead = 5;
};

// Why: an evade, or the first condition that failed.
enum class Reason : uint8_t {
    Evaded,
    Throw,        // C1: a throw (homing in TEKKEN 8)
    Homing,       // C1: the move follows D
    Hit,          // C3: it touched D
    Blocked,      // C3: D blocked it
    NotStepping,  // C4: D was not stepping at A's move start nor at any frame from there to the first active frame
    OutOfRange,   // C5
    NotInLine,    // C6 (the anticipated verdict only): D was already off the axis when the move started
    StillInLine,  // C6 (the anticipated verdict only): D was still on the axis at the first active frame
};
constexpr int kReasons = static_cast<int>(Reason::StillInLine) + 1;  // how many: the last one above, plus one
const char* Name(Reason r);
// The reasons each verdict gives: the verdict has no C6, the anticipated verdict no C3 (no contact known yet).
constexpr bool OfVerdict(Reason r) { return r != Reason::NotInLine && r != Reason::StillInLine; }
constexpr bool OfAnticipation(Reason r) { return r != Reason::Hit && r != Reason::Blocked; }

// The anticipated verdict on an attack, given Rules::ahead frames before its first active frame, where no contact can
// be known yet: whether the afterimage would be shown then, or the first condition that failed. Its C4 is the one the
// user chose on 2026-12-17: D counts as stepping if it was in a step at A's move start or at any frame from there to
// the decision (it need not be stepping any more at the first active frame; a step over before A's move started does
// not count). C1 is the verdict's. In place of the contact (C3), which only the verdict knows, it judges the line (C6):
// D in line at the start, then off it at the first active frame, judged on where A and D will be then, each going on
// as it went over its frame before (extrapolated: M1 of the research note of 2026-12-17; a step moves the same way
// from one to the next, < 1 cm apart over its first 10 frames), as C5 is.
struct Anticipation {
    Reason reason = Reason::Evaded;  // never Hit or Blocked: no contact can be known yet
    bool just = false;  // an evade whose step began at most Rules::justWindow frames before the first active frame
    uint32_t move = 0, activeStart = 0, activeEnd = 0;
    uint32_t moveFrame = 0;  // A's move frame it was given at
    uint32_t ahead = 0;      // frames before the first active frame: Rules::ahead, or fewer (`earliest`)
    bool earliest = false;   // the move's start-up was shorter (or its first frames were not seen): given at once
    float distance = 0;      // A-D at the first active frame, extrapolated
    float angleAtStart = 0, angleNow = 0;  // D off A's axis when the move started, and at this frame
    float angle = 0;                       // and at the first active frame, extrapolated
    int stepLead = -1;         // frames from the start of the step that counted to the first active frame; -1: none
    uint32_t steppedFrom = 0;  // A's move frame D was first seen stepping at (1: the move's start); 0: never
    bool stepping = false;     // D still stepping at this frame
};

struct Verdict {
    Reason reason = Reason::Evaded;
    bool just = false;  // an evade whose step began at most Rules::justWindow frames before the first active frame
    uint32_t move = 0, activeStart = 0, activeEnd = 0;
    float distance = 0;                         // A-D at the first active frame
    float angleAtStart = 0, angleAtActive = 0;  // D off A's axis, in degrees (shown, not judged)
    // Frames from the start of the step that counted to the first active frame: the step D is in then, or else the
    // first one seen from A's move start; -1: no step.
    int stepLead = -1;
    // Frames from the first active frame to the verdict's: the window's frames after its first, then the frame after
    // the window (D's contact for the last active frame is seen there for sure, see Judge).
    uint32_t waited = 0;
    Contact contact = Contact::None;          // what the attack did to D in its window (a hit winning over a block)
    Fighter defender;                         // D at the first active frame
    std::optional<Anticipation> anticipated;  // the anticipated verdict on the same move, when one was given
};
// "EVADE P2 vs P1 move 1552 active 10-10: distance 71, angle 2.5 -> 42.8, step 8 frames before -> evaded | P1 in move
// 2264: sidestep, simple 1", or "NO_EVADE ...: hit | ...": the verdict on the `attacker`'s move against the
// `defender`, and what the defender was doing at the move's first active frame (its move, its step, its simple state,
// its own attack: an attack that starts by stepping aside, Reina's 1630, shows "sidestep, simple 1, attack mid").
std::string Describe(const Verdict& v, const char* attacker, const char* defender);
// "ANTICIPATE P2 vs P1 move 1552 active 10-10 at move frame 8, 2 frame(s) ahead: distance 80, angle 2.5 -> 20.6 now ->
// 27.7, step 6 frames before (stepping from move frame 4, still) -> JUST": the anticipated verdict, where D is at this
// frame, where both will be at the first active frame, the step that counted ("(the earliest)" after the frames
// ahead: given at once; "over" when D's step ended before; "no step").
std::string Describe(const Anticipation& a, const char* attacker, const char* defender);
// What an attack does to D's afterimage (src/ghosts.*): an evade shows it, at its anticipated verdict or, when that did
// not show it, at its verdict (no evade goes without its afterimage); one shown is taken away (a short fade) once it
// no longer stands: the attack touched D in its window (as soon as D shows it) or its verdict refused it, the attack
// ended before its first active frame, or a rollback undid the frame it was shown at. Whether the afterimage is then
// seen is the echo's: one shown by another evade stays.
struct Cue {
    enum class Kind : uint8_t {
        Ahead,      // shown at the anticipated verdict, an EVADE
        Verdict,    // shown at the verdict, an EVADE its anticipated verdict did not show (or none was given)
        Refused,    // taken away: the anticipated EVADE's attack touched D (hit, blocked), or its verdict refused it
        Ended,      // taken away: the anticipated EVADE's attack ended before its first active frame
        Withdrawn,  // taken away: a rollback undid the frame it was shown at
    };
    Kind kind = Kind::Ahead;
    uint32_t move = 0;
    uint32_t ahead = 0;           // Ahead: frames before the first active frame
    Reason why = Reason::Evaded;  // Refused: hit, blocked (the contact), or the verdict's reason (homing, out_of_range)
    bool Shows() const { return kind == Kind::Ahead || kind == Kind::Verdict; }
};
constexpr int kCueKinds = static_cast<int>(Cue::Kind::Withdrawn) + 1;
const char* Name(Cue::Kind k);  // "ahead", "verdict", "refused", "ended", "withdrawn"
// "ANTICIPATE P2 vs P1 move 1552 (2 frame(s) before its first active frame)", "EVADE P2 vs P1 move 1552 (at the
// verdict)"; "P2 vs P1 move 1552 (hit after its anticipated EVADE)", "(the verdict: out_of_range)", "(ended before its
// first active frame)", "(withdrawn by a rollback)".
std::string Describe(const Cue& c, const char* attacker, const char* defender);

// The cues of a frame fed, or of a Rewind, in their order: two at most (the attack ending and the next one; the
// previous attack's and the current one's), four with a Rewind's and its replayed frame's together.
class Cues {
   public:
    void Add(const Cue& c) {
        if (n_ < kMax) at_[n_++] = c;
    }
    // Takes back the last cue that shows the afterimage for `move`: true if there was one.
    bool Drop(uint32_t move);
    void Clear() { n_ = 0; }
    const Cue* begin() const { return at_.data(); }
    const Cue* end() const { return at_.data() + n_; }
    int size() const { return n_; }
    bool empty() const { return n_ == 0; }

   private:
    static constexpr int kMax = 4;
    std::array<Cue, kMax> at_{};
    int n_ = 0;
};

// "ANTICIPATED P2 vs P1 move 1552 active 10-10: JUST 2 frame(s) ahead -> whiffed; the verdict: EVADE (JUST), 3
// frame(s) later" (or "-> hit; the verdict: NO_EVADE (hit), ..."): what the attack then did and what the verdict
// said, `v` the verdict on the move; with no verdict, "-> the move ended before its first active frame".
std::string Outcome(const Anticipation& a, const Verdict* v, const char* attacker, const char* defender);

// One direction of the match: A attacking D (two of them for a match). Feed it every game frame, in order. The verdict
// is the user's rule of 2026-12-18: an attack that whiffs (C3), not a throw nor homing (C1), on a D that was stepping
// at its start or at any frame of its start-up up to its first active frame (C4), within range then (C5), is an evade.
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
    // The anticipated verdict given at the frame fed last: at the first frame of A's attack at most Rules::ahead
    // frames before its first active frame (seen before that frame or at it), once a move; the verdict on the move
    // carries it too. A rollback that undoes its frame gives it again in the replay.
    const std::optional<Anticipation>& Anticipated() const { return anticipated_; }
    // An anticipated verdict on a move that ended at the frame fed last, before its first active frame: no verdict
    // will carry it.
    const std::optional<Anticipation>& Unanswered() const { return unanswered_; }
    // What A's attacks did to D's afterimage at the frame fed last, or at the last Rewind (Cue): shown at an
    // anticipated EVADE, or at the verdict's EVADE it did not show; taken away when that does not stand. A reveal and
    // its taking back at the same frame (an attack whose start-up is too short to be anticipated before its contact
    // shows) make no cue.
    const Cues& Cued() const { return cues_; }
    // A rollback of `frames` frames: the frames to come replay them. What was seen in the frames undone is forgotten
    // (the move's start, its first active frame, a contact, D's step, a verdict); what came before them stays. The
    // latest verdict, if it was given in the frames undone: it is withdrawn (its ghost goes, it is not counted), the
    // replay decides again. (Two verdicts in the frames undone would take two moves judged within as many frames: a
    // rollback lasts 1 to 4 frames online.)
    std::optional<Verdict> Rewind(uint32_t frames);
    // Whether an EVADE may still come: D stepped since A's attack started, and as things stand at the frame fed last
    // it would be one (C1 may still see homing during the start-up, the range is known at the first active frame, a
    // contact may still come before the window ends). D's afterimage waits for it: a step over during the start-up
    // still counts; in Practice on 2026-12-16, 7 of 75 evades were given on the frame D left its step (a jab or a walk
    // out of it), or the frame after.
    bool Pending() const { return at_.on && !at_.decided && Why() == Reason::Evaded; }

   private:
    struct Attempt {
        bool on = false, active = false, decided = false;  // active: its first active frame was seen
        bool homing = false;                               // a frame of its start-up said it homes in
        bool anticipated = false;                          // its anticipated verdict was given
        bool shown = false;                                // an evade of it shows D's afterimage (Cued)
        uint32_t move = 0, lastFrame = 0;
        uint32_t steppedFrom = 0;  // A's move frame D was first seen stepping at, from the move's start on (C4)
        uint64_t openedAt = 0, activatedAt = 0, contactAt = 0, anticipatedAt = 0, shownAt = 0;  // when, in frames fed
        uint64_t steppedAt = 0, stepBegan = 0;  // when D was first seen stepping, and when that step began (0: never)
        Fighter startA, startD;
        Verdict v;
        Anticipation ahead;
        Contact contact = Contact::None;
    };
    // The verdict on the attempt, were its window over now (before its first active frame: on what is known yet).
    Reason Why() const;
    // Where the hitboxes go from A at `a`, and D at `d`: their distance and D's angle off that axis (C5, C6).
    std::pair<float, float> Aim(const Fighter& a, const Fighter& d) const;
    std::optional<Verdict> Close();
    void Open(const Fighter& a, const Fighter& d);
    void Activate(const Fighter& a, const Fighter& d);
    void Touch(const Fighter& d);                      // D's contact at this frame, a hit winning over a block
    void Stepped(const Fighter& a, const Fighter& d);  // D stepping at this frame of the start-up (C4)
    // The anticipated verdict at this frame, A and D as they were at the frame fed before (`before`: that frame was
    // fed) to tell how they go on.
    void Anticipate(const Fighter& a, const Fighter& d, bool before);
    std::optional<Verdict> Advance(const Fighter& a, const Fighter& d, bool before);  // Feed, once the frame is counted
    void Show(Cue::Kind kind, uint32_t ahead);  // an evade of the attempt shows D's afterimage now
    void Unshow(Cue::Kind kind, Reason why);    // the one it shows does not stand

    Rules rules_;
    Attempt at_;
    std::optional<Verdict> given_;  // the latest verdict, given when givenAt_ frames were fed: a rollback withdraws it
    uint64_t givenAt_ = 0;
    uint64_t frames_ = 0;    // frames fed
    StepWatch step_;         // when D's current step began, in frames fed
    Fighter lastA_, lastD_;  // A and D at the frame fed last (lastAt_; 0: not kept)
    uint64_t lastAt_ = 0;
    std::optional<Anticipation> anticipated_, unanswered_;  // given or left without a verdict at the frame fed last
    Cues cues_;
    struct Shown {  // the afterimage shown by the attempt that ended last, as long as it stands: a rollback may undo it
        bool on = false;
        uint64_t at = 0;
        uint32_t move = 0;
    } prior_;
};

}  // namespace zanzo::evade
