#ifndef WEBP_PLAY_PLAYLIST_H
#define WEBP_PLAY_PLAYLIST_H

#include "animation.h"
#include <memory>
#include <ostream>

namespace wp {
struct Media {
    Animation animation;
    Timeline timeline;
    Playback playback;

    Media(const std::string& path, std::size_t cacheBytes,
          int loops, bool playing, double speed, Millis now);
};

class Playlist {
    std::vector<std::string> files_;
    std::size_t index_;
    std::size_t cacheBytes_;
    int loops_;
    std::auto_ptr<Media> current_;
    Playlist(const Playlist&);
    Playlist& operator=(const Playlist&);
public:
    Playlist(const std::vector<std::string>& files, std::size_t cacheBytes,
             int loops, bool playing, double speed, Millis now);
    Media& media() { return *current_; }
    const Media& media() const { return *current_; }
    std::size_t index() const { return index_; }
    std::size_t count() const { return files_.size(); }
    const std::string& path() const { return files_[index_]; }
    bool canMove(int dir) const {
        return dir < 0 ? index_ > 0 :
               dir > 0 && index_ + 1 < files_.size();
    }
    bool move(int dir, Millis now, std::ostream& errors);
};
}
#endif
