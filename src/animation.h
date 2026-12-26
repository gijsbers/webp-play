#ifndef WEBP_PLAY_ANIMATION_H
#define WEBP_PLAY_ANIMATION_H

#include <webp/demux.h>
#include "playback.h"
#include <list>
#include <string>
#include <vector>

namespace wp {
class Animation {
    struct Frame {
        std::size_t index;
        std::vector<unsigned char> rgba;
        explicit Frame(std::size_t number) : index(number) {}
    };
    std::vector<unsigned char> bytes_;
    WebPAnimDecoder* decoder_;
    std::vector<unsigned> delays_;
    unsigned width_, height_, loops_;
    std::size_t capacity_, next_, frameBytes_;
    std::list<Frame> cache_;
    typedef std::list<Frame>::iterator CacheIterator;
    Animation(const Animation&);
    Animation& operator=(const Animation&);
    CacheIterator find(std::size_t number);
public:
    Animation(const std::string& path, std::size_t cacheBytes);
    ~Animation();
    unsigned width() const {
        return width_;
    }
    unsigned height() const {
        return height_;
    }
    unsigned loops() const {
        return loops_;
    }
    const std::vector<unsigned>& delays() const {
        return delays_;
    }
    std::size_t capacity() const {
        return capacity_;
    }
    const std::vector<unsigned char>& frame(std::size_t number);
};
}
#endif
