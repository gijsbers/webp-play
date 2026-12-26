#include "playlist.h"
#include <stdexcept>

namespace wp {
Media::Media(const std::string& path, std::size_t cacheBytes,
             int loops, bool playing, double speed, Millis now)
    : animation(path, cacheBytes), timeline(animation.delays()),
      playback(timeline, loops < 0 ? animation.loops() :
               static_cast<unsigned>(loops), playing, speed, now) {
    // Check that the first image actually decodes before replacing the
    // currently displayed file.
    animation.frame(0);
}

Playlist::Playlist(const std::vector<std::string>& files,
                   std::size_t cacheBytes, int loops, bool playing,
                   double speed, Millis now)
    : files_(files), index_(0), cacheBytes_(cacheBytes), loops_(loops) {
    if (files_.empty())
        throw std::runtime_error("Specify at least one WebP file.");
    current_.reset(new Media(files_[0], cacheBytes_, loops_, playing,
                             speed, now));
}

bool Playlist::move(int dir, Millis now, std::ostream& errors) {
    if (!dir)
        return false;
    const bool playing = media().playback.playing();
    const double speed = media().playback.speed();
    std::size_t next = index_;
    while (dir < 0 ? next > 0 : next + 1 < files_.size()) {
        next = dir < 0 ? next - 1 : next + 1;
        try {
            std::auto_ptr<Media> replacement(
                new Media(files_[next], cacheBytes_, loops_, playing,
                          speed, now));
            current_ = replacement;
            index_ = next;
            return true;
        } catch (const std::runtime_error& e) {
            errors << "webp-play: " << files_[next] << ": "
                   << e.what() << '\n';
        }
    }
    return false;
}
}
