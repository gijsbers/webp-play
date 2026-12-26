#ifndef WEBP_PLAY_PLAYBACK_H
#define WEBP_PLAY_PLAYBACK_H

#include <vector>
#include <cstddef>
#include <stdint.h>

namespace wp {
typedef uint64_t Millis;

class Timeline {
    std::vector<Millis> starts_;
public:
    explicit Timeline(const std::vector<unsigned>& durations);
    std::size_t count() const {
        return starts_.size() - 1;
    }
    Millis start(std::size_t frame) const {
        return starts_.at(frame);
    }
    Millis duration(std::size_t frame) const {
        return starts_.at(frame + 1) - starts_.at(frame);
    }
    Millis total() const {
        return starts_.back();
    }
    std::size_t at(Millis time) const;
    double position(std::size_t frame) const;
    std::size_t atPosition(double fraction) const;
};

// A held single-step control repeats independently of animation timing.
class StepRepeat {
    int direction_;
    Millis deadline_;
public:
    StepRepeat() : direction_(0), deadline_(0) {}
    void start(int direction, Millis now);
    void stop() {
        direction_ = 0;
    }
    bool active() const {
        return direction_ != 0;
    }
    Millis deadline() const {
        return deadline_;
    }
    int tick(Millis now);
};

// UI-independent transport. A mouse hold masks all playback; a direction
// hold temporarily overrides persistent play/pause, direction and rate.
class Playback {
public:
    enum Hold { NoHold, Backward, Forward, FastForward, FastBackward };
private:
    const Timeline& line_;
    std::size_t index_;
    unsigned loops_, completed_;
    bool playing_, mouse_, ended_;
    int direction_;
    double speed_;
    Hold hold_;
    Millis deadline_, mouseRemaining_;
    void resetClock(Millis now);
    bool advance(int dir, bool wrap);
public:
    Playback(const Timeline& timeline, unsigned loops, bool playing,
        double speed, Millis now);
    std::size_t index() const {
        return index_;
    }
    bool playing() const {
        return playing_;
    }
    bool mouseHeld() const {
        return mouse_;
    }
    bool active() const {
        return line_.count() > 1 && !mouse_ && (playing_ || hold_ != NoHold);
    }
    int direction() const {
        return direction_;
    }
    int effectiveDirection() const {
        if (hold_ == Backward || hold_ == FastBackward)
            return -1;
        return hold_ == NoHold ? direction_ : 1;
    }
    double speed() const {
        return speed_;
    }
    double effectiveSpeed() const {
        return (hold_ == FastForward || hold_ == FastBackward)
               ? speed_ * 4 : speed_;
    }
    Hold hold() const {
        return hold_;
    }
    Millis deadline() const {
        return deadline_;
    }
    void toggle(Millis now);
    void reverse(Millis now);
    void setSpeed(double value, Millis now);
    void mouse(bool down, Millis now);
    void key(Hold mode, Millis now);
    void release(Hold mode, Millis now);
    void unfocus(Millis now);
    void step(int direction, Millis now);
    void seek(std::size_t frame, bool pause, Millis now);
    void skip(int milliseconds, Millis now);
    bool tick(Millis now);
    void presented(Millis now) {
        resetClock(now);
    }
};
}
#endif
