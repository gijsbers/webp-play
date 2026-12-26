#include "playlist.h"
#include "playback.h"
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <sys/select.h>
#include <unistd.h>
#include <time.h>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <algorithm>
#include <limits>
#include <new>

namespace {
const char* VERSION = "0.3.0";
wp::Millis now() {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0)
        throw std::runtime_error("Cannot read monotonic clock.");
    return static_cast<wp::Millis>(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}

struct Options {
    std::vector<std::string> files;
    bool paused, info, fullscreen, help, version;
    int loops;
    unsigned cache;
    double speed;
    Options() : paused(false), info(false), fullscreen(false), help(false),
                version(false), loops(-1), cache(128), speed(1) {}
};

void help() {
    std::cout << "webp-play " << VERSION << "\n"
      "Usage: webp-play [options] FILE.webp [FILE.webp ...]\n"
      "  -c, --cache N       Frame cache in MiB (1 to 1024, default 128)\n"
      "  -f, --fullscreen    Start in fullscreen mode\n"
      "  -h, -?, --help      Show this help\n"
      "  -i, --info          Show image and timing information\n"
      "  -l, --loop          Repeat indefinitely\n"
      "  -o, --once          Play once\n"
      "  -p, --paused        Open without playing\n"
      "  -s, --speed N       Starting speed (0.25 to 8, default 1)\n"
      "  -v, --version       Show the version\n\n"
      "Space play/pause | R reverse | , / . previous/next frame\n"
      "Hold Left / Right: backward / forward\n"
      "Hold Up / Down: 4x backward / forward; hold , / . to repeat steps\n"
      "Home / End: first / last frame | PgUp / PgDn: skip 5 seconds\n"
      "Ctrl+PgUp / Ctrl+PgDn: previous / next file\n"
      "F11: fullscreen | Escape: leave fullscreen / quit | Q: quit\n"
      "- / +: slower / faster | 0: normal speed\n"
      "Hold the left mouse button to pause; wheel up/down to step while paused.\n"
      "Click or drag the timeline to seek; hold the step buttons to repeat.\n";
}

Options parse(int argc, char** argv) {
    Options o;
    bool positional = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (!positional && a == "--") {
            positional = true;
            continue;
        }
        if (!positional) {
            if (a == "-c") a = "--cache";
            else if (a == "-f") a = "--fullscreen";
            else if (a == "-h" || a == "-?") a = "--help";
            else if (a == "-i") a = "--info";
            else if (a == "-l") a = "--loop";
            else if (a == "-o") a = "--once";
            else if (a == "-p") a = "--paused";
            else if (a == "-s") a = "--speed";
            else if (a == "-v") a = "--version";
        }
        if (!positional && a == "--help") o.help = true;
        else if (!positional && a == "--version") o.version = true;
        else if (!positional && a == "--fullscreen") o.fullscreen = true;
        else if (!positional && a == "--paused") o.paused = true;
        else if (!positional && a == "--info") o.info = true;
        else if (!positional && a == "--loop") o.loops = 0;
        else if (!positional && a == "--once") o.loops = 1;
        else if (!positional && (a == "--speed" || a == "--cache")) {
            if (++i == argc)
                throw std::runtime_error("Missing value for " + a);
            char* end = 0;
            errno = 0;
            if (a == "--speed") {
                double d = std::strtod(argv[i], &end);
                if (errno || end == argv[i] || *end || !(d >= .25 && d <= 8))
                    throw std::runtime_error(
                        "Speed must be between 0.25 and 8.");
                o.speed = d;
            } else {
                const std::string v = argv[i];
                unsigned long n = std::strtoul(argv[i], &end, 10);
                if (errno || v.empty() || v.find_first_not_of(
                    "0123456789") != std::string::npos ||
                    *end || n < 1 || n > 1024)
                    throw std::runtime_error(
                        "Cache must be between 1 and 1024 MiB.");
                o.cache = static_cast<unsigned>(n);
            }
        } else {
            if (!positional && !a.empty() && a[0] == '-')
                throw std::runtime_error("Unknown option: " + a);
            o.files.push_back(a);
        }
    }
    if (o.files.empty() && !o.help && !o.version)
        throw std::runtime_error("Specify a WebP file (see --help).");
    return o;
}

std::string timestamp(wp::Millis t) {
    std::ostringstream s;
    s << t / 60000 << ':' << std::setfill('0')
      << std::setw(2) << (t / 1000) % 60
      << '.' << std::setw(3) << t % 1000;
    return s.str();
}

std::string basename(const std::string& path) {
    std::size_t n = path.rfind('/');
    return n == std::string::npos ? path : path.substr(n + 1);
}

unsigned long channel(unsigned value, unsigned long mask) {
    if (!mask) return 0;
    unsigned shift = 0;
    while ((mask & 1) == 0) {
        mask >>= 1;
        ++shift;
    }
    return static_cast<unsigned long>((static_cast<uint64_t>(value) * mask
        + 127) / 255) << shift;
}

struct Button {
    int x, w, row;
    const char* label;
    enum Action { First, Prev, Play, Next, Last, Reverse, Slower, Faster,
        Normal, Fullscreen, PrevFile, NextFile };
    Action action;
    Button(int left, int width, int r, const char* text, Action a)
        : x(left), w(width), row(r), label(text), action(a) {}
};

class Viewer {
    wp::Playlist playlist_;
    wp::Animation& anim() { return playlist_.media().animation; }
    const wp::Animation& anim() const { return playlist_.media().animation; }
    const wp::Timeline& line() const { return playlist_.media().timeline; }
    wp::Playback& player() { return playlist_.media().playback; }
    Display* display_;
    Window window_;
    GC gc_;
    XFontStruct* font_;
    Visual* visual_;
    int depth_, width_, height_;
    Atom wmDelete_, wmProtocols_, wmState_, wmFullscreen_;
    Window root_;
    XImage* image_;
    std::size_t imageIndex_;
    int iw_, ih_, ix_, iy_;
    bool running_, dirty_, scrubbing_;
    int pressed_;
    bool down_[256];
    bool detectable_;
    wp::StepRepeat repeat_;
    int repeatKey_;
    bool repeatMouse_;
    std::vector<Button> buttons_;

    void stopRepeat() {
        repeat_.stop();
        repeatKey_ = -1;
        repeatMouse_ = false;
    }
    void startRepeat(int dir, int keycode, bool mouse, wp::Millis t) {
        stopRepeat();
        repeatKey_ = keycode;
        repeatMouse_ = mouse;
        repeat_.start(dir, t);
        if (player().hold() != wp::Playback::NoHold)
            player().release(player().hold(), t);
        player().step(dir, t);
        if ((dir < 0 && player().index() == 0) ||
            (dir > 0 && player().index() + 1 == line().count()))
            stopRepeat();
        dirty_ = true;
    }

    Viewer(const Viewer&);
    Viewer& operator=(const Viewer&);
    unsigned long rgb(unsigned r, unsigned g, unsigned b) const {
        return channel(r, visual_->red_mask) | channel(g, visual_->green_mask)
            | channel(b, visual_->blue_mask);
    }
    void fill(int x, int y, int w, int h, unsigned long color) {
        if (w <= 0 || h <= 0) return;
        XSetForeground(display_, gc_, color);
        XFillRectangle(display_, window_, gc_, x, y, static_cast<unsigned>(w),
            static_cast<unsigned>(h));
    }
    void text(int x, int y, const std::string& s, unsigned long color) {
        XSetForeground(display_, gc_, color);
        XDrawString(display_, window_, gc_, x, y, s.c_str(),
                    static_cast<int>(s.size()));
    }
    int textWidth(const std::string& s) const {
        const int length = static_cast<int>(s.size());
        return font_ ? XTextWidth(font_, s.c_str(), length) : 6 * length;
    }
    void centered(int x, int w, int y, const std::string& s,
        unsigned long color) {
        text(x + (w - textWidth(s)) / 2, y, s, color);
    }
    int fontHeight() const {
        return font_ ? font_->ascent + font_->descent : 13;
    }
    int fontExtra() const {
        return std::max(0, fontHeight() - 13);
    }
    int barHeight() const {
        return 76 + 2 * fontExtra() +
            (playlist_.count() > 1 ? buttonHeight() + 4 : 0);
    }
    int buttonTop(int row = 0) const {
        return barTop() + 39 + fontExtra() + row * (buttonHeight() + 4);
    }
    int buttonHeight() const {
        return 27 + fontExtra();
    }
    int barTop() const {
        return height_ - barHeight();
    }
    void loadFont() {
        // Core X11 fonts may be bitmap-only. Prefer one additional point
        // over the server's default fixed font, then a larger bitmap alias.
        font_ = XLoadQueryFont(display_, "fixed");
        unsigned long points = 120;
        Atom pointSize = XInternAtom(display_, "POINT_SIZE", True);
        if (font_ && pointSize) {
            unsigned long actual;
            if (XGetFontProperty(font_, pointSize, &actual) && actual)
                points = actual;
        }
        std::ostringstream pattern;
        pattern << "-*-fixed-medium-r-normal-*-*-" << points + 10
               << "-*-*-*-*-iso8859-1";
        XFontStruct* larger = XLoadQueryFont(display_, pattern.str().c_str());
        if (!larger ||
            (font_ && larger->ascent + larger->descent <= fontHeight())) {
            if (larger) XFreeFont(display_, larger);
            larger = XLoadQueryFont(display_, "7x14");
        }
        if (larger) {
            if (!font_ || larger->ascent + larger->descent > fontHeight()) {
                if (font_) XFreeFont(display_, font_);
                font_ = larger;
            } else XFreeFont(display_, larger);
        }
    }
    int trackLeft() const {
        return 12;
    }
    int trackWidth() const {
        return std::max(1, width_ - 24);
    }
    int trackY() const {
        return barTop() + 11;
    }
    void destroyImage() {
        if (image_) {
            XDestroyImage(image_);
            image_ = 0;
        }
    }
    void imageGeometry(int& w, int& h) const {
        int availW = std::max(1, width_ - 12);
        int availH = std::max(1, barTop() - 12);
        double scale = std::min(static_cast<double>(availW) / anim().width(),
                              static_cast<double>(availH) / anim().height());
        w = std::max(1, static_cast<int>(anim().width() * scale + .5));
        h = std::max(1, static_cast<int>(anim().height() * scale + .5));
    }
    void createImage(int w, int h) {
        destroyImage();
        image_ = XCreateImage(display_, visual_, depth_, ZPixmap, 0, 0,
                              static_cast<unsigned>(w),
                              static_cast<unsigned>(h), 32, 0);
        if (!image_) throw std::runtime_error("Cannot create X11 image.");
        if (image_->bytes_per_line <= 0 ||
            static_cast<uint64_t>(image_->bytes_per_line) * h >
                256u * 1024u * 1024u)
            throw std::runtime_error("Display image is too large.");
        image_->data = static_cast<char*>(std::calloc(
            static_cast<std::size_t>(image_->bytes_per_line), h));
        if (!image_->data) throw std::bad_alloc();
        iw_ = w;
        ih_ = h;
    }
    void updateImage() {
        int w, h;
        imageGeometry(w, h);
        ix_ = (width_ - w) / 2;
        iy_ = (barTop() - h) / 2;
        if (image_ && w == iw_ && h == ih_ && imageIndex_ == player().index())
            return;
        if (!image_ || w != iw_ || h != ih_) createImage(w, h);
        const std::vector<unsigned char>& pixels =
            anim().frame(player().index());
        const int bytes = image_->bits_per_pixel / 8;
        const bool direct = image_->bits_per_pixel == 16
            || image_->bits_per_pixel == 24 || image_->bits_per_pixel == 32;
        // Precompute native TrueColor conversion, including 16-bit visuals.
        unsigned long red[256], green[256], blue[256];
        for (unsigned i = 0; i < 256; ++i) {
            red[i] = channel(i, visual_->red_mask);
            green[i] = channel(i, visual_->green_mask);
            blue[i] = channel(i, visual_->blue_mask);
        }
        for (int y = 0; y < h; ++y) {
            const unsigned sy = static_cast<unsigned>(
                static_cast<uint64_t>(y) * anim().height() / h);
            unsigned char* dest =
                reinterpret_cast<unsigned char*>(image_->data) +
                static_cast<std::size_t>(y) * image_->bytes_per_line;
            for (int x = 0; x < w; ++x) {
                unsigned sx = static_cast<unsigned>(
                    static_cast<uint64_t>(x) * anim().width() / w);
                const unsigned char* p = &pixels[
                    (static_cast<std::size_t>(sy) * anim().width() + sx) * 4];
                unsigned a = p[3];
                unsigned r = (p[0] * a + 25 * (255 - a) + 127) / 255;
                unsigned g = (p[1] * a + 28 * (255 - a) + 127) / 255;
                unsigned b = (p[2] * a + 31 * (255 - a) + 127) / 255;
                unsigned long pixel = red[r] | green[g] | blue[b];
                if (direct) {
                    for (int j = 0; j < bytes; ++j) {
                        int byte = image_->byte_order == LSBFirst
                                   ? j : bytes - 1 - j;
                        dest[x * bytes + j] =
                            static_cast<unsigned char>(pixel >> (8 * byte));
                    }
                } else {
                    XPutPixel(image_, x, y, pixel);
                }
            }
        }
        imageIndex_ = player().index();
    }
    void draw() {
        const bool newFrame = !image_ || imageIndex_ != player().index();
        updateImage();
        const unsigned long bg = rgb(25, 28, 31);
        const unsigned long panel = rgb(39, 44, 48);
        const unsigned long fg = rgb(237, 240, 241);
        const unsigned long muted = rgb(174, 184, 190);
        const unsigned long accent = rgb(124, 191, 165);
        // Draw the strips around the image without clearing the image area.
        fill(0, 0, width_, iy_, bg);
        fill(0, iy_ + ih_, width_, barTop() - iy_ - ih_, bg);
        fill(0, iy_, ix_, ih_, bg);
        fill(ix_ + iw_, iy_, width_ - ix_ - iw_, ih_, bg);
        XPutImage(display_, window_, gc_, image_, 0, 0, ix_, iy_, iw_, ih_);
        fill(0, barTop(), width_, barHeight(), panel);
        int x = trackLeft(), w = trackWidth(), y = trackY();
        int progress = static_cast<int>(
            line().position(player().index()) * (w - 1) + 0.5);
        fill(x, y - 2, w, 5, rgb(77, 87, 94));
        fill(x, y - 2, progress ? progress + 1 : 0, 5, accent);
        fill(x + progress - 3, y - 5, 7, 11, fg);
        std::ostringstream left, right;
        left << player().index() + 1 << " / " << line().count() << "   "
            << timestamp(line().start(player().index()))
            << " / " << timestamp(line().total());
        if (player().mouseHeld()) right << "Hold";
        else if (player().active()) right << (player().effectiveDirection() < 0
            ? "Reverse" : "Playing");
        else right << "Paused";
        right << "  " << std::setprecision(3) << player().effectiveSpeed()
            << "x";
        text(12, barTop() + 30 + fontExtra(), left.str(), muted);
        text(std::max(12, width_ - 12 - textWidth(right.str())), barTop() + 30
            + fontExtra(), right.str(), accent);
        for (std::size_t i = 0; i < buttons_.size(); ++i) {
            const Button& b = buttons_[i];
            const bool pressed = pressed_ == static_cast<int>(i);
            std::string label = b.action == Button::Play
                ? (player().playing() ? "Pause Sp" : "Play Sp") : b.label;
            const bool enabled = b.action == Button::PrevFile
                ? playlist_.canMove(-1) : b.action == Button::NextFile
                ? playlist_.canMove(1) : true;
            fill(b.x, buttonTop(b.row), b.w, buttonHeight(),
                 enabled && pressed ? rgb(84, 105, 98) : rgb(53, 61, 67));
            int baseline = buttonTop(b.row) +
                (buttonHeight() - fontHeight()) / 2 +
                (font_ ? font_->ascent : 10);
            centered(b.x, b.w, baseline, label, enabled ? fg : muted);
        }
        if (playlist_.count() > 1) {
            const Button& last = buttons_.back();
            int left = last.x + last.w + 12;
            int baseline = buttonTop(1) +
                (buttonHeight() - fontHeight()) / 2 +
                (font_ ? font_->ascent : 10);
            std::string caption = fileCaption();
            const int available = width_ - left - 12;
            if (textWidth(caption) > available) {
                while (!caption.empty() &&
                       textWidth(caption + "...") > available)
                    caption.erase(caption.size() - 1);
                caption += "...";
            }
            if (textWidth(caption) <= available)
                text(left, baseline, caption, muted);
        }
        XFlush(display_);
        // A slow seek/render should not consume the new frame's display time.
        if (newFrame) player().presented(now());
        dirty_ = false;
    }
    void seekX(int x, wp::Millis t) {
        const int n = std::max(0, std::min(trackWidth() - 1, x - trackLeft()));
        double fraction =
            static_cast<double>(n) / std::max(1, trackWidth() - 1);
        player().seek(line().atPosition(fraction), false, t);
        dirty_ = true;
    }
    int buttonAt(int x, int y) const {
        for (std::size_t i = 0; i < buttons_.size(); ++i) {
            const Button& b = buttons_[i];
            int top = buttonTop(b.row);
            if (x >= b.x && x < b.x + b.w &&
                y >= top && y < top + buttonHeight())
                return static_cast<int>(i);
        }
        return -1;
    }
    void action(Button::Action a, wp::Millis t) {
        switch (a) {
        case Button::First:
            player().seek(0, true, t);
            break;
        case Button::Prev:
            player().step(-1, t);
            break;
        case Button::Play:
            player().toggle(t);
            break;
        case Button::Next:
            player().step(1, t);
            break;
        case Button::Last:
            player().seek(line().count() - 1, true, t);
            break;
        case Button::Reverse:
            player().reverse(t);
            break;
        case Button::Slower:
            player().setSpeed(player().speed() / 1.25, t);
            break;
        case Button::Faster:
            player().setSpeed(player().speed() * 1.25, t);
            break;
        case Button::Normal:
            player().setSpeed(1, t);
            break;
        case Button::Fullscreen:
            fullscreen(2);
            break;
        case Button::PrevFile:
            switchFile(-1, t);
            break;
        case Button::NextFile:
            switchFile(1, t);
            break;
        }
        dirty_ = true;
    }
    static wp::Playback::Hold holdFor(KeySym k) {
        if (k == XK_Left) return wp::Playback::Backward;
        if (k == XK_Right) return wp::Playback::Forward;
        if (k == XK_Down) return wp::Playback::FastForward;
        if (k == XK_Up) return wp::Playback::FastBackward;
        return wp::Playback::NoHold;
    }
    void key(XKeyEvent& ev, bool press, wp::Millis t) {
        KeySym k = XLookupKeysym(&ev, 0);
        wp::Playback::Hold h = holdFor(k);
        unsigned c = ev.keycode;
        if (!press) {
            if (c < 256) down_[c] = false;
            if (repeatKey_ == static_cast<int>(c)) stopRepeat();
            if (h != wp::Playback::NoHold) player().release(h, t);
            dirty_ = true;
            return;
        }
        // Both kinds of hold use our own clock, not X11 autorepeat.
        if (c < 256 && down_[c])
            return;
        if (c < 256) down_[c] = true;
        stopRepeat();
        if (k == XK_comma || k == XK_period) {
            startRepeat(k == XK_comma ? -1 : 1, static_cast<int>(c), false, t);
            return;
        }
        if (h != wp::Playback::NoHold) {
            player().key(h, t);
            dirty_ = true;
            return;
        }
        switch (k) {
        case XK_Escape:
            if (isFullscreen())
                fullscreen(0);
            else
                running_ = false;
            break;
        case XK_F11:
            action(Button::Fullscreen, t);
            break;
        case XK_q:
        case XK_Q:
            running_ = false;
            break;
        case XK_space:
            action(Button::Play, t);
            break;
        case XK_r:
        case XK_R:
            action(Button::Reverse, t);
            break;
        case XK_Home:
            action(Button::First, t);
            break;
        case XK_End:
            action(Button::Last, t);
            break;
        case XK_Page_Up:
            if (ev.state & ControlMask)
                switchFile(-1, t);
            else
                player().skip(-5000, t);
            dirty_ = true;
            break;
        case XK_Page_Down:
            if (ev.state & ControlMask)
                switchFile(1, t);
            else
                player().skip(5000, t);
            dirty_ = true;
            break;
        case XK_minus:
        case XK_KP_Subtract:
            action(Button::Slower, t);
            break;
        case XK_plus:
        case XK_equal:
        case XK_KP_Add:
            action(Button::Faster, t);
            break;
        case XK_0:
        case XK_KP_0:
            action(Button::Normal, t);
            break;
        default:
            break;
        }
    }
    void event(XEvent& e) {
        wp::Millis t = now();
        switch (e.type) {
        case Expose:
            dirty_ = true;
            break;
        case ConfigureNotify:
            width_ = e.xconfigure.width;
            height_ = e.xconfigure.height;
            dirty_ = true;
            break;
        case FocusOut:
            stopRepeat();
            player().unfocus(t);
            std::memset(down_, 0, sizeof(down_));
            pressed_ = -1;
            scrubbing_ = false;
            dirty_ = true;
            break;
        case ClientMessage:
            if (e.xclient.message_type == wmProtocols_ &&
                e.xclient.format == 32 &&
                static_cast<Atom>(e.xclient.data.l[0]) == wmDelete_)
                running_ = false;
            break;
        case DestroyNotify:
            window_ = 0;
            running_ = false;
            break;
        case KeyPress:
            key(e.xkey, true, t);
            break;
        case KeyRelease:
            // Filter synthetic release/press pairs on old X servers.
            if (!detectable_ &&
                XEventsQueued(display_, QueuedAfterReading) > 0) {
                XEvent next;
                XPeekEvent(display_, &next);
                if (next.type == KeyPress &&
                    next.xkey.time == e.xkey.time &&
                    next.xkey.keycode == e.xkey.keycode) {
                    XNextEvent(display_, &next);
                    break;
                }
            }
            key(e.xkey, false, t);
            break;
        case ButtonPress:
            if (e.xbutton.button == Button1) {
                stopRepeat();
                player().mouse(true, t);
                pressed_ = buttonAt(e.xbutton.x, e.xbutton.y);
                scrubbing_ = e.xbutton.y >= barTop() &&
                             e.xbutton.y <= barTop() + 21;
                if (scrubbing_)
                    seekX(e.xbutton.x, t);
                if (pressed_ >= 0) {
                    Button::Action a = buttons_[pressed_].action;
                    if (a == Button::Prev || a == Button::Next)
                        startRepeat(a == Button::Prev ? -1 : 1, -1, true, t);
                }
                dirty_ = true;
            } else if ((e.xbutton.button == Button4 ||
                        e.xbutton.button == Button5) && !player().active()) {
                int dir = e.xbutton.button == Button4 ? -1 : 1;
                if (player().mouseHeld()) {
                    std::size_t f = player().index();
                    if (dir < 0 && f > 0)
                        --f;
                    if (dir > 0 && f + 1 < line().count())
                        ++f;
                    player().seek(f, false, t);
                } else {
                    player().step(dir, t);
                }
                dirty_ = true;
            }
            break;
        case MotionNotify:
            if (scrubbing_ && player().mouseHeld())
                seekX(e.xmotion.x, t);
            if (repeatMouse_ && buttonAt(e.xmotion.x, e.xmotion.y) != pressed_)
                stopRepeat();
            break;
        case ButtonRelease:
            if (e.xbutton.button == Button1) {
                if (scrubbing_)
                    seekX(e.xbutton.x, t);
                int hit = buttonAt(e.xbutton.x, e.xbutton.y);
                int was = pressed_;
                scrubbing_ = false;
                pressed_ = -1;
                if (repeatMouse_)
                    stopRepeat();
                player().mouse(false, t);
                if (hit >= 0 && hit == was &&
                    buttons_[hit].action != Button::Prev &&
                    buttons_[hit].action != Button::Next)
                    action(buttons_[hit].action, t);
                dirty_ = true;
            }
            break;
        default:
            break;
        }
    }
    void addButton(int w, const char* label, Button::Action a, int row = 0) {
        int x = buttons_.empty() || buttons_.back().row != row
            ? 12 : buttons_.back().x + buttons_.back().w + 4;
        const std::string longest = a == Button::Play ? "Pause Sp" : label;
        buttons_.push_back(Button(x, std::max(w, textWidth(longest) + 12),
                                  row, label, a));
    }
    std::string fileCaption() const {
        std::ostringstream s;
        if (playlist_.count() > 1)
            s << '[' << playlist_.index() + 1 << '/' << playlist_.count()
              << "] ";
        s << basename(playlist_.path());
        return s.str();
    }
    std::string title() const {
        return "webp-play - " + fileCaption();
    }
    void switchFile(int dir, wp::Millis t) {
        stopRepeat();
        const bool mouseHeld = player().mouseHeld();
        if (!playlist_.move(dir, t, std::cerr))
            return;
        // Never reuse the previous file's pixels, even at frame zero.
        destroyImage();
        player().presented(now());
        if (mouseHeld)
            player().mouse(true, now());
        pressed_ = -1;
        scrubbing_ = false;
        Xutf8SetWMProperties(display_, window_, title().c_str(), "webp-play",
                            0, 0, 0, 0, 0);
        setNetName();
        dirty_ = true;
    }
    void setNetName() {
        const std::string name = title();
        Atom utf8 = XInternAtom(display_, "UTF8_STRING", False);
        Atom netName = XInternAtom(display_, "_NET_WM_NAME", False);
        XChangeProperty(display_, window_, netName, utf8, 8, PropModeReplace,
            reinterpret_cast<const unsigned char*>(name.data()),
            static_cast<int>(name.size()));
    }
    bool isFullscreen() const {
        Atom type = None;
        int format = 0;
        unsigned long count = 0, after = 0;
        unsigned char* data = 0;
        bool found = false;
        if (XGetWindowProperty(display_, window_, wmState_, 0, 1024, False,
                               XA_ATOM, &type, &format, &count, &after,
                               &data) == Success && type == XA_ATOM &&
            format == 32 && data) {
            const Atom* atoms = reinterpret_cast<const Atom*>(data);
            for (unsigned long i = 0; i < count; ++i)
                if (atoms[i] == wmFullscreen_)
                    found = true;
        }
        if (data)
            XFree(data);
        return found;
    }
    void fullscreen(long action) {
        // EWMH: 0 removes, 1 adds, 2 toggles the requested WM state.
        XEvent event;
        std::memset(&event, 0, sizeof(event));
        event.xclient.type = ClientMessage;
        event.xclient.window = window_;
        event.xclient.message_type = wmState_;
        event.xclient.format = 32;
        event.xclient.data.l[0] = action;
        event.xclient.data.l[1] = wmFullscreen_;
        event.xclient.data.l[3] = 1; // Normal application.
        XSendEvent(display_, root_, False,
                   SubstructureRedirectMask | SubstructureNotifyMask, &event);
        XFlush(display_);
    }
    void cleanup() {
        destroyImage();
        if (display_) {
            if (font_) XFreeFont(display_, font_);
            if (gc_) XFreeGC(display_, gc_);
            if (window_) XDestroyWindow(display_, window_);
            XCloseDisplay(display_);
        }
    }
public:
    Viewer(const Options& o, int argc, char** argv)
        : playlist_(o.files, static_cast<std::size_t>(o.cache) * 1024 * 1024,
                    o.loops, !o.paused, o.speed, now()),
          display_(0), window_(0), gc_(0), font_(0), visual_(0), depth_(0),
          width_(0), height_(0), wmDelete_(0), wmProtocols_(0), wmState_(0),
          wmFullscreen_(0), root_(0), image_(0), imageIndex_(0),
          iw_(0), ih_(0), ix_(0), iy_(0), running_(true), dirty_(true),
          scrubbing_(false), pressed_(-1), detectable_(false),
          repeatKey_(-1), repeatMouse_(false) {
        std::memset(down_, 0, sizeof(down_));
        try {
            display_ = XOpenDisplay(0);
            if (!display_)
                throw std::runtime_error(
                    "Cannot open X11 display (check DISPLAY).");
            int screen = DefaultScreen(display_);
            root_ = RootWindow(display_, screen);
            visual_ = DefaultVisual(display_, screen);
            depth_ = DefaultDepth(display_, screen);
            if (visual_->c_class != TrueColor)
                throw std::runtime_error(
                    "This viewer requires a TrueColor X11 visual.");
            loadFont();
            addButton(50, "|< Home", Button::First);
            addButton(47, "<  ,", Button::Prev);
            addButton(72, "Play", Button::Play);
            addButton(47, ">  .", Button::Next);
            addButton(50, "End >|", Button::Last);
            addButton(62, "Rev R", Button::Reverse);
            addButton(42, "- ", Button::Slower);
            addButton(42, "+ ", Button::Faster);
            addButton(54, "1x  0", Button::Normal);
            addButton(50, "F11", Button::Fullscreen);
            if (playlist_.count() > 1) {
                addButton(84, "< File", Button::PrevFile, 1);
                addButton(84, "File >", Button::NextFile, 1);
            }
            int minWidth = 560;
            for (std::size_t i = 0; i < buttons_.size(); ++i)
                minWidth = std::max(minWidth, buttons_[i].x +
                                    buttons_[i].w + 12);
            // Allow the largest supported frame count and duration, even
            // when the next animation is much longer than the first.
            minWidth = std::max(minWidth,
                textWidth("1000000 / 1000000   99999:59.999 / 99999:59.999")
                + textWidth("Playing  0.313x") + 36);
            int minHeight = 104 + barHeight();
            width_ = std::max(minWidth,
                std::min(static_cast<int>(anim().width()) + 12,
                         DisplayWidth(display_, screen) - 50));
            height_ = std::max(minHeight,
                std::min(static_cast<int>(anim().height()) + barHeight() + 12,
                         DisplayHeight(display_, screen) - 70));
            window_ = XCreateSimpleWindow(display_, root_, 0, 0, width_, height_, 0, 0, rgb(25, 28, 31));
            gc_ = XCreateGC(display_, window_, 0, 0);
            if (!window_ || !gc_)
                throw std::runtime_error("Cannot create X11 window.");
            if (font_) XSetFont(display_, gc_, font_->fid);
            XClassHint cls;
            char instance[] = "webp-play", klass[] = "WebpPlay";
            cls.res_name = instance;
            cls.res_class = klass;
            XSizeHints hints;
            std::memset(&hints, 0, sizeof(hints));
            hints.flags = PMinSize;
            hints.min_width = minWidth;
            hints.min_height = minHeight;
            XWMHints wmHints;
            std::memset(&wmHints, 0, sizeof(wmHints));
            wmHints.flags = InputHint | StateHint;
            wmHints.input = True;
            wmHints.initial_state = NormalState;
            Xutf8SetWMProperties(display_, window_, title().c_str(),
                                 "webp-play", argv, argc, &hints, &wmHints,
                                 &cls);
            setNetName();
            unsigned long pid = static_cast<unsigned long>(getpid());
            Atom wmPid = XInternAtom(display_, "_NET_WM_PID", False);
            XChangeProperty(display_, window_, wmPid, XA_CARDINAL, 32,
                            PropModeReplace,
                            reinterpret_cast<unsigned char*>(&pid), 1);
            wmState_ = XInternAtom(display_, "_NET_WM_STATE", False);
            wmFullscreen_ = XInternAtom(display_, "_NET_WM_STATE_FULLSCREEN",
                                       False);
            if (o.fullscreen)
                XChangeProperty(display_, window_, wmState_, XA_ATOM, 32,
                    PropModeReplace,
                    reinterpret_cast<unsigned char*>(&wmFullscreen_), 1);
            wmDelete_ = XInternAtom(display_, "WM_DELETE_WINDOW", False);
            wmProtocols_ = XInternAtom(display_, "WM_PROTOCOLS", False);
            XSetWMProtocols(display_, window_, &wmDelete_, 1);
            Bool supported = False;
            detectable_ = XkbSetDetectableAutoRepeat(display_, True,
                &supported) && supported;
            XSelectInput(display_, window_, ExposureMask | StructureNotifyMask
                | KeyPressMask | KeyReleaseMask | ButtonPressMask
                | ButtonReleaseMask | ButtonMotionMask | FocusChangeMask);
            XMapWindow(display_, window_);
        } catch (...) {
            cleanup();
            throw;
        }
    }
    ~Viewer() {
        cleanup();
    }
    void run() {
        while (running_) {
            while (running_ && XPending(display_)) {
                XEvent e;
                XNextEvent(display_, &e);
                event(e);
            }
            if (!running_) break;
            // Present frame zero of a newly opened file before ticking,
            // even if loading, decoding or setting up X11 took a while.
            if (dirty_ && !image_)
                draw();
            wp::Millis t = now();
            int dir = repeat_.tick(t);
            if (dir) {
                player().step(dir, t);
                if ((dir < 0 && player().index() == 0) ||
                    (dir > 0 && player().index() + 1 == line().count()))
                    stopRepeat();
                dirty_ = true;
            }
            const bool before = player().active();
            if (player().tick(t) || before != player().active()) dirty_ = true;
            if (dirty_) draw();
            if (XPending(display_)) continue;
            int fd = ConnectionNumber(display_);
            if (fd < 0 || fd >= FD_SETSIZE)
                throw std::runtime_error(
                    "X11 connection descriptor out of range.");
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(fd, &rfds);
            timeval timeout;
            timeval* wait = 0;
            if (player().active() || repeat_.active()) {
                wp::Millis deadline = player().active() ? player().deadline()
                    : repeat_.deadline();
                if (repeat_.active())
                    deadline = std::min(deadline, repeat_.deadline());
                wp::Millis current = now(), d = deadline > current ? deadline
                    - current : 0;
                timeout.tv_sec = static_cast<long>(d / 1000);
                timeout.tv_usec = static_cast<long>((d % 1000) * 1000);
                wait = &timeout;
            }
            if (select(fd + 1, &rfds, 0, 0, wait) < 0 && errno != EINTR)
                throw std::runtime_error("X11 event wait failed.");
        }
    }
};
}

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            help();
            return 0;
        }
        Options o = parse(argc, argv);
        if (o.help) {
            help();
            return 0;
        }
        if (o.version) {
            std::cout << "webp-play " << VERSION << '\n';
            return 0;
        }
        if (o.info) {
            bool failed = false;
            for (std::size_t i = 0; i < o.files.size(); ++i) {
                try {
                    wp::Animation animation(o.files[i],
                        static_cast<std::size_t>(o.cache) * 1024 * 1024);
                    wp::Timeline line(animation.delays());
                    if (o.files.size() > 1)
                        std::cout << o.files[i] << ":\n";
                    std::cout << animation.width() << " x "
                        << animation.height() << " pixels\n"
                        << line.count() << " frames\n" << line.total()
                        << " ms (minimum 10 ms per frame)\n"
                        << "File loop count: " << animation.loops()
                        << " (0 = unlimited)\n";
                } catch (const std::runtime_error& e) {
                    std::cerr << "webp-play: " << o.files[i] << ": "
                              << e.what() << '\n';
                    failed = true;
                }
            }
            return failed ? 1 : 0;
        }
        Viewer viewer(o, argc, argv);
        viewer.run();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "webp-play: " << e.what() << '\n';
        return 1;
    }
}
