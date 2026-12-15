#include "echo.h"

#include <cmath>
#include <cstdio>

namespace zanzo::echo {

int Echo::Start(const Rules& rules) {
    const int hide = Stop();
    *this = Echo{};
    rules_ = rules;
    if (rules_.delay < 1) rules_.delay = 1;
    if (rules_.delay > kMaxDelay) rules_.delay = kMaxDelay;
    if (rules_.life < 1) rules_.life = 1;
    on_ = true;
    return hide;
}

int Echo::Stop() {
    const int hide = on_ ? shown_ : -1;
    on_ = false;
    shown_ = -1;
    return hide;
}

Step Echo::Feed(const Sample& now) {
    Step out;
    if (!on_) return out;
    ++k_;
    // What the fighter did, noted until the end (the log's candidates), frozen or not.
    double moved = 0;
    if (k_ == 0) {
        tapMove_ = now.move;
    } else {
        moved = std::sqrt((now.x - last_.x) * (now.x - last_.x) + (now.y - last_.y) * (now.y - last_.y) +
                          (now.z - last_.z) * (now.z - last_.z));
        travelled_ += moved;
        if (k_ < kKept) moved_[k_] = static_cast<float>(moved);
        if (now.move != last_.move) {
            if (moves_ < kMoves) {
                moveAt_[moves_] = k_;
                moveTo_[moves_] = now.move;
            }
            ++moves_;
            if (movingFrom_ >= 0 && moveOnceMoving_ < 0) moveOnceMoving_ = k_;
        }
        if (movingFrom_ < 0 && moved >= rules_.moving) movingFrom_ = k_;  // the step begins
    }
    last_ = now;
    if (k_ >= rules_.life) {  // its time is up
        out.over = true;
        out.hide = Stop();
        return out;
    }
    if (end_ != End::None) return out;  // frozen: the same copy, fading
    if (k_ > 0) {                       // has the step ended?
        if (movingFrom_ >= 0) {
            if (moved > fastest_) fastest_ = moved;
            if (moved < rules_.stillRatio * fastest_) {
                if (stillRun_++ == 0) stillFrom_ = k_;
            } else {
                stillRun_ = 0;
                stillFrom_ = -1;
            }
            if (stillRun_ >= rules_.stillFrames) end_ = End::Stopped;
        } else if (k_ >= rules_.startFrames) {
            end_ = End::NeverMoved;
        }
        if (end_ != End::None) {  // it stays on the copy shown until now
            frozenAt_ = k_;
            frozenOn_ = ShownFrame(k_ - 1, rules_.delay);
            return out;
        }
    }
    out.write = Written(k_, rules_.delay);
    const int show = echo::Shown(k_, rules_.delay);
    if (show != shown_) {
        out.hide = shown_;
        out.show = show;
        shown_ = show;
    }
    return out;
}

float Echo::Fade() const {
    if (k_ < 0) return 1.0F;
    const float left = 1.0F - static_cast<float>(k_) / static_cast<float>(rules_.life);
    return left > 0 ? left : 0.0F;
}

std::string Echo::Describe() const {
    char b[256];
    snprintf(b, sizeof b, "delay %d, life %d, %d frame(s): tap in move %u, moves", rules_.delay, rules_.life, k_ + 1,
             tapMove_);
    std::string out = b;
    for (int i = 0; i < moves_ && i < kMoves; ++i)
        out += " " + std::to_string(moveTo_[i]) + "@" + std::to_string(moveAt_[i]);
    if (moves_ > kMoves) out += " ...";
    if (moves_ == 0) out += " none";
    if (movingFrom_ >= 0)
        snprintf(b, sizeof b, "; moving from %d (fastest %.1f, %.1f in all)", movingFrom_, fastest_, travelled_);
    else
        snprintf(b, sizeof b, "; never moving (%.1f in all)", travelled_);
    out += b;
    if (end_ == End::Stopped)
        snprintf(b, sizeof b, ", still from %d -> frozen at %d on frame %d (stopped)", stillFrom_, frozenAt_,
                 frozenOn_);
    else if (end_ == End::NeverMoved)
        snprintf(b, sizeof b, " -> frozen at %d on frame %d (no step)", frozenAt_, frozenOn_);
    else
        snprintf(b, sizeof b, "; not frozen");
    out += b;
    out += " | first move change once moving: " + (moveOnceMoving_ >= 0 ? std::to_string(moveOnceMoving_) : "none");
    out += " | per frame:";
    for (int i = 1; i <= k_ && i < kKept; ++i) {
        snprintf(b, sizeof b, " %.1f", static_cast<double>(moved_[i]));
        out += b;
    }
    return out;
}

}  // namespace zanzo::echo
