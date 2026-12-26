# webp-play 0.3.0

A small X11 viewer for playing animated WebP images, with simple mouse and keyboard controls. Open one or more files from the command line, pause at an interesting moment, step through the images, or replay a section. It is particularly useful for animations produced by [pgn-animate](https://gijsbers.github.io/pgn-diagram/), but works with ordinary WebP images too.

## Build and install

C++98, Xlib and libwebp (including its demux library). There is no GUI toolkit, browser, video player, image conversion program or engine dependency.

On openSUSE Leap 15.6, install the development packages if necessary:

```sh
sudo zypper install gcc-c++ make libX11-devel libwebp-devel
make
sudo make install
```

On Debian/Ubuntu the equivalent packages are `g++ make libx11-dev libwebp-dev`. Package names may vary with the distribution.

The Makefile installs the executable and manual under `/usr/local`. As usual, `PREFIX`, `BINDIR`, `MANDIR` and `DESTDIR` can be overridden. Use `make -B` after unpacking a new version over an old executable or changing compilation flags.

## Open a file

```sh
webp-play game.webp
webp-play --paused game.webp
webp-play --speed 0.5 --loop game.webp
webp-play -p first.webp second.webp third.webp
webp-play -f game.webp
```

There is no file chooser. With several files, use the file buttons or Ctrl+Page Up / Ctrl+Page Down to switch in the given order; there is no wrap. Each newly opened file starts at its first frame, preserving the selected speed and play/pause mode, with forward playback. Invalid later files are reported to stderr and skipped; an invalid first file is an error. Resize the window to resize the image; its proportions are retained. The controls show the current frame and time, total duration, playback direction and speed. Click or drag the timeline to seek. Its left and right ends represent the first and last frame, respectively; the actual frame durations are unchanged.

## Mouse

- Hold Button1 (left button) anywhere in the window to pause temporarily. Release it to restore the previous playback mode.
- Click a control button to perform its action on release. The previous/next frame buttons step immediately on press and repeat while held.
- Click or drag the timeline to seek. Playback remains paused while the mouse is held; releasing it restores the prior playback mode.
- With playback paused (including a temporary Button1 hold), wheel up steps back one frame; wheel down advances one frame. A wheel step during a temporary hold does not cancel the underlying playback mode.

## Keyboard

All the onscreen buttons have keyboard shortcuts.

| Key | Action |
|---|---|
| Space | Toggle play/pause |
| R | Toggle forward/reverse playback direction |
| , / . | Previous/next frame; hold to repeat, remain paused |
| Hold Left | Temporarily play backward |
| Hold Right | Temporarily play forward |
| Hold Up | Temporarily play backward at 4× the selected speed |
| Hold Down | Temporarily play forward at 4× the selected speed |
| Home / End | First/last frame and pause |
| Page Up / Page Down | Skip 5 seconds back/forward and pause |
| Ctrl+Page Up / Ctrl+Page Down | Previous/next file |
| F11 | Toggle fullscreen |
| - / + (or =) | Slower/faster, in 25% steps |
| 0 | Reset to normal speed |
| Esc | Exit fullscreen, otherwise quit |
| Q | Quit |

Pressing an arrow key advances one frame immediately and then plays in that direction while the key is held. Releasing it restores the earlier playing or paused mode. Temporary direction holds stop at the ends instead of looping. The left mouse button overrides all temporary or normal playback. Losing focus cancels temporary holds and step repeat so the controls cannot remain stuck. Single-step repeat starts after 350 ms, then steps every 100 ms independently of playback speed; it stops at either end without wrapping.

## Options

| Option | Meaning |
|---|---|
| `-c`, `--cache N` | Decoded-frame cache in MiB, 1–1024 (default 128) |
| `-f`, `--fullscreen` | Start in fullscreen mode |
| `-h`, `-?`, `--help` | Show help |
| `-i`, `--info` | Show dimensions, frame count, duration and loop count of each file |
| `-l`, `--loop` | Repeat indefinitely |
| `-o`, `--once` | Play once |
| `-p`, `--paused` | Start paused |
| `-s`, `--speed N` | Initial speed, 0.25–8 (default 1) |
| `-v`, `--version` | Show version |

Without a loop override, the WebP file's own loop count is respected. A zero loop count means repeat indefinitely.

