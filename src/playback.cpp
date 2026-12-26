#include "playback.h"
#include <algorithm>
#include <stdexcept>
#include <limits>

namespace wp {
Timeline::Timeline(const std::vector<unsigned>& durations) {
    if (durations.empty())
        throw std::runtime_error("No images in the animation.");
    starts_.push_back(0);
    for (std::size_t i = 0; i < durations.size(); ++i) {
        // Avoid busy-looping on zero-duration or extremely short frames.
        Millis d = std::max(10u, durations[i]);
        if (starts_.back() > std::numeric_limits<Millis>::max() - d)
            throw std::runtime_error("Animation duration is too large.");
        starts_.push_back(starts_.back() + d);
    }
}

std::size_t Timeline::at(Millis time) const {
    if (time >= total()) return count() - 1;
    return static_cast<std::size_t>(std::upper_bound(starts_.begin(),
        starts_.end(), time) - starts_.begin() - 1);
}

// The slider represents frame positions, not elapsed dwell time. In
// particular, the start of the final frame is the right-hand endpoint.
double Timeline::position(std::size_t frame) const {
    return count() == 1 ? 0.0 :
        static_cast<double>(start(frame)) / start(count() - 1);
}

std::size_t Timeline::atPosition(double fraction) const {
    if (fraction <= 0.0 || count() == 1)
        return 0;
    if (fraction >= 1.0)
        return count() - 1;
    return at(static_cast<Millis>(fraction * start(count() - 1) + 0.5));
}

void StepRepeat::start(int direction, Millis now) {
    direction_ = direction;
    deadline_ = now + 350;
}

int StepRepeat::tick(Millis now) {
    if (!active() || now < deadline_) return 0;
    deadline_ = now + 100;
    return direction_;
}

Playback::Playback(const Timeline& timeline, unsigned loops, bool playing,
    double speed, Millis now)
    : line_(timeline), index_(0), loops_(loops), completed_(0),
      playing_(playing && timeline.count() > 1), mouse_(false), ended_(false),
      direction_(1), speed_(1), hold_(NoHold), deadline_(now),
      mouseRemaining_(0) {
    setSpeed(speed, now);
}

void Playback::resetClock(Millis now) {
    double delay =
        static_cast<double>(line_.duration(index_)) / effectiveSpeed();
    Millis wait = std::max<Millis>(1, static_cast<Millis>(delay + 0.5));
    deadline_ = now + wait;
    if (mouse_) mouseRemaining_ = wait;
}

void Playback::toggle(Millis now) {
    if (line_.count() == 1) return;
    if (!playing_ && ended_) {
        index_ = direction_ > 0 ? 0 : line_.count() - 1;
        completed_ = 0;
        ended_ = false;
    }
    playing_ = !playing_;
    resetClock(now);
}

void Playback::reverse(Millis now) {
    direction_ = -direction_;
    completed_ = 0;
    ended_ = false;
    resetClock(now);
}

void Playback::setSpeed(double value, Millis now) {
    speed_ = std::max(0.25, std::min(8.0, value));
    resetClock(now);
}

void Playback::mouse(bool down, Millis now) {
    if (mouse_ == down) return;
    if (down) {
        mouseRemaining_ = deadline_ > now ? deadline_ - now : 0;
        mouse_ = true;
    } else {
        mouse_ = false;
        deadline_ = now + mouseRemaining_;
    }
}

bool Playback::advance(int dir, bool wrap) {
    if (dir > 0 && index_ + 1 < line_.count()) {
        ++index_;
        return true;
    }
    if (dir < 0 && index_ > 0) {
        --index_;
        return true;
    }
    if (!wrap) return false;
    if (loops_ && ++completed_ >= loops_) {
        playing_ = false;
        ended_ = true;
        return false;
    }
    index_ = dir > 0 ? 0 : line_.count() - 1;
    return true;
}

void Playback::key(Hold mode, Millis now) {
    if (mode == NoHold || mode == hold_) return;
    hold_ = mode;
    ended_ = false;
    completed_ = 0;
    if (!mouse_) advance(effectiveDirection(), false);
    resetClock(now);
}

void Playback::release(Hold mode, Millis now) {
    if (hold_ == mode) {
        hold_ = NoHold;
        resetClock(now);
    }
}

void Playback::unfocus(Millis now) {
    hold_ = NoHold;
    mouse_ = false;
    resetClock(now);
}

void Playback::step(int direction, Millis now) {
    playing_ = false;
    ended_ = false;
    completed_ = 0;
    advance(direction, false);
    resetClock(now);
}

void Playback::seek(std::size_t frame, bool pause, Millis now) {
    index_ = std::min(frame, line_.count() - 1);
    if (pause) playing_ = false;
    completed_ = 0;
    ended_ = false;
    resetClock(now);
}

void Playback::skip(int milliseconds, Millis now) {
    Millis t = line_.start(index_);
    if (milliseconds < 0) {
        Millis delta = static_cast<Millis>(-static_cast<int64_t>(
            milliseconds));
        t = delta > t ? 0 : t - delta;
    } else {
        Millis delta = static_cast<Millis>(milliseconds);
        t = delta > line_.total() - t ? line_.total() : t + delta;
    }
    seek(line_.at(t), true, now);
}

bool Playback::tick(Millis now) {
    if (!active() || now < deadline_) return false;
    bool changed = advance(effectiveDirection(), hold_ == NoHold);
    // Holds stop at the edge, never wrap; releasing resumes the old mode.
    resetClock(now);
    return changed;
}
}
