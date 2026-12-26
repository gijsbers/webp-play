CPPFLAGS += -Isrc
CXXFLAGS ?= -O2
WARN = -std=c++98 -Wall -Wextra -Wpedantic
LDLIBS += -lX11 -lwebpdemux -lwebp

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
MANDIR ?= $(PREFIX)/share/man
INSTALL ?= install

SOURCES = src/main.cpp src/animation.cpp src/playback.cpp src/playlist.cpp
HEADERS = src/animation.h src/playback.h src/playlist.h

.PHONY: all install clean
all: webp-play

webp-play: Makefile $(SOURCES) $(HEADERS)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(WARN) $(SOURCES) $(LDFLAGS) $(LDLIBS) -o $@

install: webp-play
	$(INSTALL) -d "$(DESTDIR)$(BINDIR)" "$(DESTDIR)$(MANDIR)/man1"
	$(INSTALL) -m 755 webp-play "$(DESTDIR)$(BINDIR)/webp-play"
	$(INSTALL) -m 644 man/webp-play.1 "$(DESTDIR)$(MANDIR)/man1/webp-play.1"

clean:
	rm -f webp-play
