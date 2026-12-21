CC = gcc
CFLAGS = -O2 -Wall -Wextra $(shell pkg-config --cflags sdl3 vorbisfile libavformat libavcodec libswscale libswresample libavutil) -I/usr/include/SDL3_ttf
LDFLAGS = $(shell pkg-config --libs sdl3 vorbisfile libavformat libavcodec libswscale libswresample libavutil) -lSDL3_ttf -lm
SRC = main.c engine.c grpimg.c ui_assets.c cfg.c audio.c debug.c patch.c movie.c
HDR = engine.h ui_assets.h cfg.h audio.h debug.h patch.h movie.h charaview.inc
BINDIR ?= /usr/local/bin
DESTDIR ?=

.PHONY: all install uninstall clean

all: lune lune-debug

lune: $(SRC) $(HDR)
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LDFLAGS)

# Debug build: overlay (script trace, input signals, click positions) on by default.
# SIM_DEBUG=0 disables it at runtime; lune can also enable it with SIM_DEBUG=1.
lune-debug: $(SRC) $(HDR)
	$(CC) $(CFLAGS) -g -DDEBUG_BUILD -o $@ $(SRC) $(LDFLAGS)

install: all
	install -d "$(DESTDIR)$(BINDIR)"
	install -m 755 lune "$(DESTDIR)$(BINDIR)/lune"
	install -m 755 lune-debug "$(DESTDIR)$(BINDIR)/lune-debug"

uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/lune" "$(DESTDIR)$(BINDIR)/lune-debug"

clean:
	rm -f lune lune-debug
