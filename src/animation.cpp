#include "animation.h"
#include <algorithm>
#include <climits>
#include <fstream>
#include <stdexcept>

namespace wp {
Animation::Animation(const std::string& path, std::size_t cacheBytes)
    : decoder_(0), width_(0), height_(0), loops_(0), capacity_(1), next_(0),
        frameBytes_(0) {
    // The compressed file must remain alive while libwebp refers to it.
    std::ifstream input(path.c_str(), std::ios::binary | std::ios::ate);
    if (!input) throw std::runtime_error("Cannot open: " + path);
    std::streamoff size = input.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(512) * 1024 * 1024)
        throw std::runtime_error("WebP file is empty or larger than 512 MiB.");
    bytes_.resize(static_cast<std::size_t>(size));
    input.seekg(0, std::ios::beg);
    if (!input.read(reinterpret_cast<char*>(&bytes_[0]), size))
        throw std::runtime_error("Cannot read: " + path);

    WebPData data;
    data.bytes = &bytes_[0];
    data.size = bytes_.size();
    WebPAnimDecoderOptions options;
    if (!WebPAnimDecoderOptionsInit(&options))
        throw std::runtime_error("Incompatible libwebp version.");
    options.color_mode = MODE_RGBA;
    options.use_threads = 0;
    decoder_ = WebPAnimDecoderNew(&data, &options);
    if (!decoder_)
        throw std::runtime_error("Invalid or unsupported WebP image.");
    try {
        WebPAnimInfo info;
        if (!WebPAnimDecoderGetInfo(decoder_, &info))
            throw std::runtime_error(
                "Cannot read WebP animation information.");
        width_ = info.canvas_width;
        height_ = info.canvas_height;
        loops_ = info.loop_count;
        const uint64_t pixels = static_cast<uint64_t>(width_) * height_;
        if (!pixels || pixels > 64u * 1024u * 1024u)
            throw std::runtime_error("WebP canvas exceeds 64 million pixels.");
        if (!info.frame_count || info.frame_count > 1000000)
            throw std::runtime_error("Invalid or excessive WebP frame count.");
        frameBytes_ = static_cast<std::size_t>(pixels) * 4;
        capacity_ = std::max<std::size_t>(1,
            std::min<std::size_t>(512, cacheBytes / frameBytes_));
        const WebPDemuxer* demux = WebPAnimDecoderGetDemuxer(decoder_);
        WebPIterator it;
        if (!demux || !WebPDemuxGetFrame(demux, 1, &it))
            throw std::runtime_error("Cannot read the WebP frame table.");
        try {
            uint64_t end = 0;
            do {
                if (it.duration < 0 || delays_.size() >= info.frame_count)
                    throw std::runtime_error("Invalid WebP frame timing.");
                end += static_cast<unsigned>(it.duration);
                // The libwebp animation decoder uses signed millisecond timestamps.
                if (end > INT_MAX)
                    throw std::runtime_error(
                        "WebP timing exceeds decoder range.");
                delays_.push_back(static_cast<unsigned>(it.duration));
            } while (WebPDemuxNextFrame(&it));
        } catch (...) {
            WebPDemuxReleaseIterator(&it);
            throw;
        }
        WebPDemuxReleaseIterator(&it);
        if (delays_.size() != info.frame_count)
            throw std::runtime_error("Incomplete WebP frame table.");
    } catch (...) {
        WebPAnimDecoderDelete(decoder_);
        decoder_ = 0;
        throw;
    }
}

Animation::~Animation() {
    WebPAnimDecoderDelete(decoder_);
}

Animation::CacheIterator Animation::find(std::size_t number) {
    for (CacheIterator i = cache_.begin(); i != cache_.end(); ++i)
        if (i->index == number) return i;
    return cache_.end();
}

const std::vector<unsigned char>& Animation::frame(std::size_t number) {
    if (number >= delays_.size())
        throw std::runtime_error("Frame number out of range.");
    CacheIterator hit = find(number);
    if (hit != cache_.end()) {
        cache_.splice(cache_.begin(), cache_, hit);
        return cache_.front().rgba;
    }
    if (number < next_) {
        WebPAnimDecoderReset(decoder_);
        next_ = 0;
    }
    // A long seek need not cache all preceding frames. Retain the recent
    // history so backward stepping usually needs no further decoding.
    const std::size_t first = number >= capacity_ - 1
        ? number - (capacity_ - 1) : 0;
    while (next_ <= number) {
        uint8_t* pixels = 0;
        int timestamp = 0;
        if (!WebPAnimDecoderGetNext(decoder_, &pixels, &timestamp) || !pixels)
            throw std::runtime_error("Cannot decode WebP frame.");
        if (next_ >= first) {
            hit = find(next_);
            if (hit == cache_.end()) {
                if (cache_.size() >= capacity_) cache_.pop_back();
                cache_.push_front(Frame(next_));
                cache_.front().rgba.assign(pixels, pixels + frameBytes_);
            } else {
                cache_.splice(cache_.begin(), cache_, hit);
            }
        }
        ++next_;
    }
    return cache_.front().rgba;
}
}
