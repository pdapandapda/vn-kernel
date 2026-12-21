# 三内核统一启动器（lune / advhd / krkr）
#
#   make            构建统一前端 + 三个内核动态库到 build/
#   make frontend   只构建 build/bin/vnrun
#   make lune       只构建 build/lib/liblune_kernel.so
#   make advhd      只构建 build/lib/libadvhd_kernel.so
#   make krkr       只构建 build/lib/libkrkr_kernel.so（首次编译 krkr 约需几分钟）
#   make install    安装 vnrun 到 $(BINDIR)，内核库到 $(VN_LIBDIR)
#   make clean      清理构建产物

ROOT      := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
BUILD     := $(ROOT)/build
LIBDIR    := $(BUILD)/lib
BINDIR    := $(BUILD)/bin
JOBS      ?= $(shell nproc)
PREFIX    ?= /usr/local
VN_LIBDIR ?= $(PREFIX)/lib/vn-kernel

KRKR_DIR   := $(ROOT)/kernels/krkr

.PHONY: all kernels frontend lune advhd krkr krkr-exe clean install uninstall sync-upstream

all: frontend kernels

kernels: lune advhd krkr

frontend: $(BINDIR)/vnrun
# krkr 内核通过 TVPNativeExeDir + "Res/" 查找 DroidSansFallback.ttf / default.cur，
# 所以 Res 必须放在 vnrun 可执行文件旁边。
$(BINDIR)/vnrun: $(ROOT)/frontend/vnrun.c $(ROOT)/include/vn_kernel.h | $(BINDIR)
	$(CC) -O2 -Wall -Wextra -I$(ROOT)/include -o $@ $(ROOT)/frontend/vnrun.c -ldl
	mkdir -p $(BINDIR)/Res
	cp -f $(KRKR_DIR)/Res/* $(BINDIR)/Res/

# ---------------- lune ----------------
lune: $(LIBDIR)/liblune_kernel.so
$(LIBDIR)/liblune_kernel.so: $(wildcard $(ROOT)/kernels/lune/sdl3/*.c $(ROOT)/kernels/lune/sdl3/*.h $(ROOT)/kernels/lune/sdl3/*.inc $(ROOT)/kernels/lune/sdl3/Makefile) $(ROOT)/include/vn_kernel.h | $(LIBDIR)
	$(MAKE) -C $(ROOT)/kernels/lune/sdl3 liblune_kernel.so
	cp -f $(ROOT)/kernels/lune/sdl3/liblune_kernel.so $@

# ---------------- advhd ----------------
ADVHD_SRC := $(shell find $(ROOT)/kernels/advhd/src $(ROOT)/kernels/advhd/third_party -type f 2>/dev/null) $(ROOT)/kernels/advhd/CMakeLists.txt $(ROOT)/include/vn_kernel.h

advhd: $(LIBDIR)/libadvhd_kernel.so
$(LIBDIR)/libadvhd_kernel.so: $(ADVHD_SRC) | $(LIBDIR)
	cmake -S $(ROOT)/kernels/advhd -B $(ROOT)/kernels/advhd/build -DCMAKE_BUILD_TYPE=Release >/dev/null
	cmake --build $(ROOT)/kernels/advhd/build --target advhd_kernel -j$(JOBS)
	cp -f $(ROOT)/kernels/advhd/build/libadvhd_kernel.so $@

# ---------------- krkr ----------------
# krkr 源码量大，直接交给 ninja 增量构建；顶层只负责同步产物。
krkr: $(LIBDIR)/libkrkr_kernel.so
$(LIBDIR)/libkrkr_kernel.so: $(ROOT)/scripts/build_krkr.sh $(ROOT)/include/vn_kernel.h \
        $(wildcard $(ROOT)/kernels/krkr/CMakeLists.txt $(ROOT)/kernels/krkr/cmake/*.txt $(ROOT)/kernels/krkr/cmake/compat/*.cmake) \
        $(wildcard $(ROOT)/kernels/krkr/cpp/kernel/*.cpp) | $(LIBDIR)
	bash $(ROOT)/scripts/build_krkr.sh
	cp -f $(KRKR_DIR)/build-linux/libkrkr_kernel.so $@

# 独立可执行版 krkr（不经过 vnrun）：kernels/krkr/build-linux-exe/krkrsdl3，旁带 Res/
krkr-exe:
	bash $(ROOT)/scripts/build_krkr.sh exe

$(BINDIR) $(LIBDIR):
	mkdir -p $@

# ---------------- 上游同步（git subtree → GitHub 三个仓库/四个分支） ----------------
sync-upstream:
	bash $(ROOT)/scripts/sync_upstream.sh $(CHANNELS)

# ---------------- install / clean ----------------
install: all
	install -d "$(DESTDIR)$(PREFIX)/bin" "$(DESTDIR)$(VN_LIBDIR)"
	install -m 755 $(BINDIR)/vnrun "$(DESTDIR)$(PREFIX)/bin/vnrun"
	install -d "$(DESTDIR)$(PREFIX)/bin/Res"
	install -m 644 $(KRKR_DIR)/Res/* "$(DESTDIR)$(PREFIX)/bin/Res/"
	install -m 755 $(LIBDIR)/liblune_kernel.so "$(DESTDIR)$(VN_LIBDIR)/"
	install -m 755 $(LIBDIR)/libadvhd_kernel.so "$(DESTDIR)$(VN_LIBDIR)/"
	install -m 755 $(LIBDIR)/libkrkr_kernel.so "$(DESTDIR)$(VN_LIBDIR)/"

uninstall:
	rm -f "$(DESTDIR)$(PREFIX)/bin/vnrun" \
	      "$(DESTDIR)$(VN_LIBDIR)/liblune_kernel.so" \
	      "$(DESTDIR)$(VN_LIBDIR)/libadvhd_kernel.so" \
	      "$(DESTDIR)$(VN_LIBDIR)/libkrkr_kernel.so"

clean:
	rm -rf $(BUILD)
	$(MAKE) -C $(ROOT)/kernels/lune/sdl3 clean
	rm -rf $(ROOT)/kernels/advhd/build $(KRKR_DIR)/build-linux $(KRKR_DIR)/build-linux-exe $(KRKR_DIR)/third_party/plutovg/build
