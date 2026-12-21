CC = gcc
CFLAGS = -O2 -Wall -Wextra $(shell pkg-config --cflags sdl3 vorbisfile libavformat libavcodec libswscale libswresample libavutil) -I/usr/include/SDL3_ttf
LDFLAGS = $(shell pkg-config --libs sdl3 vorbisfile libavformat libavcodec libswscale libswresample libavutil) -lSDL3_ttf -lm
SRC = main.c engine.c grpimg.c ui_assets.c cfg.c audio.c debug.c patch.c movie.c
HDR = engine.h ui_assets.h cfg.h audio.h debug.h patch.h movie.h charaview.inc
BINDIR ?= /usr/local/bin
DESTDIR ?=
# 合并仓库：统一前端通过 dlopen 加载 liblune_kernel.so
VN_INCLUDES = -I$(CURDIR)/../../../include
KCFLAGS = $(CFLAGS) -fPIC $(VN_INCLUDES)
LUNE_LIB_SRC = engine.c grpimg.c ui_assets.c cfg.c audio.c debug.c patch.c movie.c
LUNE_LIB_OBJ = main.lune.o kernel_entry.o $(LUNE_LIB_SRC:.c=.pic.o)

.PHONY: all install uninstall clean kernel-lib

all: lune lune-debug

kernel-lib: liblune_kernel.so

liblune_kernel.so: $(LUNE_LIB_OBJ)
	$(CC) -shared -o $@ $(LUNE_LIB_OBJ) $(LDFLAGS)

main.lune.o: main.c $(HDR)
	$(CC) $(KCFLAGS) -Dmain=lune_main -c $< -o $@

kernel_entry.o: kernel_entry.c ../../../include/vn_kernel.h
	$(CC) $(KCFLAGS) -c $< -o $@

%.pic.o: %.c $(HDR)
	$(CC) $(KCFLAGS) -c $< -o $@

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
	rm -f lune lune-debug liblune_kernel.so *.o
