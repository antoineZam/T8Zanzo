#include "echo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace zanzo::echo {

int Echo::Start(const Rules& rules) {
    const int hide = Stop();
    *this = Echo{};
    rules_ = rules;
    if (rules_.delay < 1) rules_.delay = 1;
    if (rules_.delay > kMaxDelay) rules_.delay = kMaxDelay;
    if (rules_.life < 1) rules_.life = 1;
    on_ = true;
    if (!rules_.hidden) {  // seen from its first frame
        visible_ = true;
        revealedAt_ = 0;
    }
    Stepped();
    return hide;
}

int Echo::Reveal() {
    if (!on_) return -1;
    revealing_ = !visible_;
    if (visible_) return -1;  // already shown (by an earlier reveal)
    visible_ = true;
    if (revealedAt_ < 0) revealedAt_ = k_ + 1;
    return shown_;
}

int Echo::Withdraw() {
    if (!on_ || !revealing_) return -1;
    revealing_ = visible_ = false;
    hiddenAt_ = k_;
    return shown_;
}

void Echo::Stepped() {
    if (!on_) return;
    if (steps_ < kNoted) stepAt_[steps_] = k_ + 1;  // the step's frame is the next one fed
    ++steps_;
}

int Echo::Stop() {
    const int hide = on_ && visible_ ? shown_ : -1;
    on_ = visible_ = revealing_ = false;
    shown_ = -1;
    return hide;
}

Step Echo::Feed(const Sample& now, bool awaited) {
    Step out;
    if (!on_) return out;
    ++k_;
    // What the fighter did, noted until the end (for the log), frozen or not.
    double moved = 0;
    if (k_ == 0) {
        firstMove_ = now.move;
    } else {
        moved = std::sqrt((now.x - last_.x) * (now.x - last_.x) + (now.y - last_.y) * (now.y - last_.y) +
                          (now.z - last_.z) * (now.z - last_.z));
        travelled_ += moved;
        if (k_ < kKept) moved_[k_] = static_cast<float>(moved);
        if (now.move != last_.move) {
            if (moves_ < kNoted) {
                moveAt_[moves_] = k_;
                moveTo_[moves_] = now.move;
            }
            ++moves_;
        }
        if (movingFrom_ < 0 && moved >= rules_.moving) movingFrom_ = k_;
    }
    last_ = now;
    // Its time is up (counted from when it was first shown), or it is hidden and no evade can show it any more.
    const bool timeUp = revealedAt_ >= 0 && k_ - revealedAt_ >= rules_.life;
    if (timeUp || (!visible_ && !awaited)) {
        out.over = true;
        out.dropped = !timeUp;
        out.hide = Stop();
        return out;
    }
    const bool seen = visible_;
    const int before = shown_;
    Follow(moved, out);
    if (seen) Count(before, moved);
    return out;
}

void Echo::Count(int before, double moved) {
    if (shown_ != before)
        ++(shown_ >= 0 && gap_[shown_] >= rules_.moving ? seen_.skipped : seen_.fresh);
    else if (end_ != End::None && moved >= rules_.moving)
        ++seen_.held;
    else
        ++seen_.waiting;
}

void Echo::Follow(double moved, Step& out) {
    auto turn = [&](End why, int on) {
        if (nTurns_ < kNoted) turns_[nTurns_] = Turn{k_, on, why};
        ++nTurns_;
    };
    if (k_ > 0 && end_ == End::None) {  // following: does the body stop?
        if (stepFrom_ < 0 && moved >= rules_.moving) stepFrom_ = k_;
        if (stepFrom_ >= 0) {
            if (moved > fastest_) fastest_ = moved;
            stillRun_ = moved < rules_.stillRatio * fastest_ ? stillRun_ + 1 : 0;
            if (stillRun_ >= rules_.stillFrames && k_ >= rules_.minFrames) end_ = End::Stopped;
        } else if (k_ >= rules_.startFrames) {
            end_ = End::NeverMoved;
        }
        if (end_ != End::None) {  // it stays on the copy shown until now
            frozenOn_ = shown_ >= 0 ? writtenAt_[shown_] : -1;
            turn(end_, frozenOn_);
            uncopied_ = std::max(uncopied_, moved);
            return;
        }
    } else if (end_ != End::None) {  // frozen: does the body move again?
        const double still = rules_.stillRatio * fastest_;
        if (moved < rules_.moving || moved < still) {  // the same copy, fading
            uncopied_ = std::max(uncopied_, moved);
            return;
        }
        end_ = End::None;                                        // a new movement: followed from where the echo stopped
        stepFrom_ = k_;
        fastest_ = moved;
        stillRun_ = 0;
        turn(End::None, -1);
    }
    ++v_;
    out.write = Written(v_, rules_.delay);
    writtenAt_[out.write] = k_;
    gap_[out.write] = std::exchange(uncopied_, 0.0);
    const int show = echo::Shown(v_, rules_.delay);
    if (show != shown_) {
        if (visible_) {  // hidden, the ring goes on all the same: a Reveal shows the copy of `delay` frames ago
            out.hide = shown_;
            out.show = show;
        }
        shown_ = show;
    }
}

float Echo::Fade() const {
    if (revealedAt_ < 0) return 1.0F;
    const float life = static_cast<float>(rules_.life), half = life / 2;
    const float k = static_cast<float>(k_ - revealedAt_);
    if (k <= half) return 1.0F;
    const float left = (life - k) / (life - half);
    return left > 0 ? left : 0.0F;
}

std::string Echo::Describe() const {
    char b[256];
    snprintf(b, sizeof b, "delay %d, life %d, %d frame(s), ", rules_.delay, rules_.life, k_ + 1);
    std::string out = b;
    out += revealedAt_ < 0 ? "never shown" : "shown from " + std::to_string(revealedAt_);
    if (hiddenAt_ >= 0) out += ", hidden again at " + std::to_string(hiddenAt_);
    if (revealedAt_ >= 0) {
        snprintf(b, sizeof b, " (%d new pose(s), %d waiting, %d held, %d skipped)", seen_.fresh, seen_.waiting,
                 seen_.held, seen_.skipped);
        out += b;
    }
    out += ": steps at";
    for (int i = 0; i < steps_ && i < kNoted; ++i) out += " " + std::to_string(stepAt_[i]);
    if (steps_ > kNoted) out += " ...";
    out += ", first move " + std::to_string(firstMove_) + ", moves";
    for (int i = 0; i < moves_ && i < kNoted; ++i)
        out += " " + std::to_string(moveTo_[i]) + "@" + std::to_string(moveAt_[i]);
    if (moves_ > kNoted) out += " ...";
    if (moves_ == 0) out += " none";
    if (movingFrom_ >= 0)
        snprintf(b, sizeof b, "; moving from %d (%.1f in all)", movingFrom_, travelled_);
    else
        snprintf(b, sizeof b, "; never moving (%.1f in all)", travelled_);
    out += b;
    for (int i = 0; i < nTurns_ && i < kNoted; ++i) {
        const Turn& t = turns_[i];
        if (t.why == End::None)
            snprintf(b, sizeof b, "%s follows again at %d", i ? "," : ";", t.at);
        else
            snprintf(b, sizeof b, "%s frozen at %d on frame %d (%s)", i ? "," : ";", t.at, t.on,
                     t.why == End::Stopped ? "stopped" : "no step");
        out += b;
    }
    if (nTurns_ > kNoted) out += " ...";
    if (nTurns_ == 0) out += "; never frozen";
    out += " | per frame:";
    for (int i = 1; i <= k_ && i < kKept; ++i) {
        snprintf(b, sizeof b, " %.1f", static_cast<double>(moved_[i]));
        out += b;
    }
    return out;
}

}  // namespace zanzo::echo
