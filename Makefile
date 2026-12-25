# 六内核统一启动器（lune / advhd / krkr / yuris / siglus / artemis）
#
#   make            构建统一前端 + 六个内核动态库到 build/
#   make frontend   只构建 build/bin/vnrun 与 build/bin/vnrun-debug
#   make lune       只构建 build/lib/liblune_kernel.so
#   make advhd      只构建 build/lib/libadvhd_kernel.so
#   make krkr       只构建 build/lib/libkrkr_kernel.so（首次编译 krkr 约需几分钟）
#   make yuris      只构建 build/lib/libyuris_kernel.so + yu-cli（Rust）
#   make siglus     只构建 build/lib/libsiglus_kernel.so + siglus_engine（Rust）
#   make artemis    只构建 build/lib/libartemis_kernel.so + artemis-linux（C++）
#   make install    安装 vnrun 到 $(BINDIR)，内核库/运行程序到 $(VN_LIBDIR)
#   make clean      清理构建产物
#
# 权限约定：所有目标一律以【普通用户】执行，不要 sudo make ...。
#   - 编译步骤（cargo/rustup/rustc、cmake、devkitA64）使用当前用户环境；
#   - 只有写入系统目录的安装步骤（install 写 $(PREFIX)，switch-portlibs 写
#     /opt/devkitpro/portlibs/switch）会由脚本自动调用 sudo。
#   - 若 PREFIX/DESTDIR 已可写，则完全不会调用 sudo；也可设 VN_NO_SUDO=1 只做 stage。

ROOT      := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
BUILD     := $(ROOT)/build
LIBDIR    := $(BUILD)/lib
BINDIR    := $(BUILD)/bin
JOBS      ?= $(shell nproc)
PREFIX    ?= /usr/local
VN_LIBDIR ?= $(PREFIX)/lib/vn-kernel

# 仅当目标安装根目录不可写且当前不是 root 时，才给 install/uninstall 命令加 sudo。
# 通过向上查找已存在的父目录判断可写性，因此 `make install DESTDIR=/tmp/x` 不会误触发 sudo。
VN_SUDO := $(shell d="$(DESTDIR)$(PREFIX)"; while [ ! -e "$$d" ] && [ "$$d" != "/" ]; do d=$$(dirname "$$d"); done; if [ "$$(id -u)" -ne 0 ] && [ ! -w "$$d" ]; then echo sudo; fi)

ifeq ($(shell id -u),0)
$(warning [vn-kernel] 检测到以 root 运行 make：请改用普通用户执行；make install / make switch-portlibs 会自动在写系统目录时调用 sudo。)
endif

KRKR_DIR   := $(ROOT)/kernels/krkr
YURIS_DIR  := $(ROOT)/kernels/yuris
SIGLUS_DIR := $(ROOT)/kernels/siglus
ARTEMIS_DIR := $(ROOT)/kernels/artemis

.PHONY: all kernels frontend lune advhd krkr krkr-exe yuris siglus artemis vnrun-switch lune-switch advhd-switch artemis-switch krkr-switch siglus-switch switch-kernels switch switch-portlibs clean install uninstall sync-upstream

# Switch 自编依赖（SDL3/ttf/image、plutovg、mesa-switch GL/VK）源码构建并装入 portlibs
switch-portlibs:
	bash $(ROOT)/scripts/build_switch_portlibs.sh

# Switch 统一前端 vnrun（launcher NRO）: build/switch/vnrun.nro
vnrun-switch:
	bash $(ROOT)/scripts/build_vnrun_switch.sh
lune-switch:
	bash $(ROOT)/scripts/build_lune_switch.sh
advhd-switch:
	bash $(ROOT)/scripts/build_advhd_switch.sh
artemis-switch:
	bash $(ROOT)/scripts/build_artemis_switch.sh
krkr-switch:
	bash $(ROOT)/scripts/build_krkr_switch.sh
siglus-switch:
	bash $(ROOT)/scripts/build_siglus_switch.sh
switch-kernels: lune-switch advhd-switch artemis-switch krkr-switch siglus-switch
# 全部 Switch 产物（启动器 + 已移植内核 NRO）输出到 build/switch/
switch: vnrun-switch switch-kernels

all: frontend kernels

kernels: lune advhd krkr yuris siglus artemis

frontend: $(BINDIR)/vnrun $(BINDIR)/vnrun-debug
# krkr 内核通过 TVPNativeExeDir + "Res/" 查找 DroidSansFallback.ttf / default.cur，
# 所以 Res 必须放在 vnrun 可执行文件旁边。
#
# vnrun        = 干净版：默认不输出任何内核调试信息（仅警告/错误）
# vnrun-debug  = 调试版（-DVNRUN_DEBUG=1）：默认输出全部内核的调试/跟踪信息
# 两者是同一份源码，按需选择，不再需要 lune-debug 之类单独调试版。
$(BINDIR)/vnrun: $(ROOT)/frontend/vnrun.c $(ROOT)/include/vn_kernel.h | $(BINDIR)
	$(CC) -O2 -Wall -Wextra -I$(ROOT)/include -o $@ $(ROOT)/frontend/vnrun.c -ldl
	mkdir -p $(BINDIR)/Res
	cp -f $(KRKR_DIR)/Res/* $(BINDIR)/Res/

$(BINDIR)/vnrun-debug: $(ROOT)/frontend/vnrun.c $(ROOT)/include/vn_kernel.h | $(BINDIR)
	$(CC) -O2 -Wall -Wextra -I$(ROOT)/include -DVNRUN_DEBUG=1 -o $@ $(ROOT)/frontend/vnrun.c -ldl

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

# ---------------- yuris / siglus / artemis ----------------
# 三个内核的运行程序独立可执行（Rust / C++），本仓库用 wrappers/exec_kernel.c
# 把它们封装成导出同一 vn_kernel_api 的 *.so（execv 转发）；执行文件与 .so
# 放在同一目录（build/lib 或安装后的 $(VN_LIBDIR)）。
YURIS_SRC := $(ROOT)/scripts/build_yuris.sh $(ROOT)/wrappers/exec_kernel.c $(ROOT)/include/vn_kernel.h \
	$(YURIS_DIR)/Cargo.toml $(YURIS_DIR)/Cargo.lock \
	$(shell find $(YURIS_DIR)/crates $(YURIS_DIR)/yu-emote $(YURIS_DIR)/third_party/swash -type f \( -name '*.rs' -o -name 'Cargo.toml' \) 2>/dev/null)
SIGLUS_SRC := $(ROOT)/scripts/build_siglus.sh $(ROOT)/wrappers/exec_kernel.c $(ROOT)/include/vn_kernel.h \
	$(SIGLUS_DIR)/Cargo.toml $(SIGLUS_DIR)/Cargo.lock \
	$(shell find $(SIGLUS_DIR)/crates $(SIGLUS_DIR)/vendor $(SIGLUS_DIR)/define -type f 2>/dev/null)
ARTEMIS_SRC := $(ROOT)/scripts/build_artemis.sh $(ROOT)/wrappers/exec_kernel.c $(ROOT)/include/vn_kernel.h \
	$(ARTEMIS_DIR)/CMakeLists.txt \
	$(shell find $(ARTEMIS_DIR)/src $(ARTEMIS_DIR)/cmake $(ARTEMIS_DIR)/third_party -type f 2>/dev/null)

yuris: $(LIBDIR)/libyuris_kernel.so
$(LIBDIR)/libyuris_kernel.so: $(YURIS_SRC) | $(LIBDIR)
	bash $(ROOT)/scripts/build_yuris.sh

siglus: $(LIBDIR)/libsiglus_kernel.so
$(LIBDIR)/libsiglus_kernel.so: $(SIGLUS_SRC) | $(LIBDIR)
	bash $(ROOT)/scripts/build_siglus.sh

artemis: $(LIBDIR)/libartemis_kernel.so
$(LIBDIR)/libartemis_kernel.so: $(ARTEMIS_SRC) | $(LIBDIR)
	bash $(ROOT)/scripts/build_artemis.sh

$(BINDIR) $(LIBDIR):
	mkdir -p $@

# ---------------- 上游同步（git subtree → GitHub 上游仓库/分支） ----------------
sync-upstream:
	bash $(ROOT)/scripts/sync_upstream.sh $(CHANNELS)

# ---------------- install / clean ----------------
# install 先以普通用户完成 all 构建，随后仅安装命令按需 sudo。
install: all
	$(VN_SUDO) install -d "$(DESTDIR)$(PREFIX)/bin" "$(DESTDIR)$(VN_LIBDIR)"
	$(VN_SUDO) install -m 755 $(BINDIR)/vnrun "$(DESTDIR)$(PREFIX)/bin/vnrun"
	$(VN_SUDO) install -m 755 $(BINDIR)/vnrun-debug "$(DESTDIR)$(PREFIX)/bin/vnrun-debug"
	$(VN_SUDO) install -d "$(DESTDIR)$(PREFIX)/bin/Res"
	$(VN_SUDO) install -m 644 $(KRKR_DIR)/Res/* "$(DESTDIR)$(PREFIX)/bin/Res/"
	$(VN_SUDO) install -m 755 $(LIBDIR)/liblune_kernel.so "$(DESTDIR)$(VN_LIBDIR)/"
	$(VN_SUDO) install -m 755 $(LIBDIR)/libadvhd_kernel.so "$(DESTDIR)$(VN_LIBDIR)/"
	$(VN_SUDO) install -m 755 $(LIBDIR)/libkrkr_kernel.so "$(DESTDIR)$(VN_LIBDIR)/"
	$(VN_SUDO) install -m 755 $(LIBDIR)/libyuris_kernel.so "$(DESTDIR)$(VN_LIBDIR)/"
	$(VN_SUDO) install -m 755 $(LIBDIR)/libsiglus_kernel.so "$(DESTDIR)$(VN_LIBDIR)/"
	$(VN_SUDO) install -m 755 $(LIBDIR)/libartemis_kernel.so "$(DESTDIR)$(VN_LIBDIR)/"
	$(VN_SUDO) install -m 755 $(LIBDIR)/yu-cli "$(DESTDIR)$(VN_LIBDIR)/yu-cli"
	$(VN_SUDO) install -m 755 $(LIBDIR)/siglus_engine "$(DESTDIR)$(VN_LIBDIR)/siglus_engine"
	$(VN_SUDO) install -m 755 $(LIBDIR)/artemis-linux "$(DESTDIR)$(VN_LIBDIR)/artemis-linux"

uninstall:
	$(VN_SUDO) rm -f "$(DESTDIR)$(PREFIX)/bin/vnrun" "$(DESTDIR)$(PREFIX)/bin/vnrun-debug" \
	      "$(DESTDIR)$(VN_LIBDIR)/liblune_kernel.so" \
	      "$(DESTDIR)$(VN_LIBDIR)/libadvhd_kernel.so" \
	      "$(DESTDIR)$(VN_LIBDIR)/libkrkr_kernel.so" \
	      "$(DESTDIR)$(VN_LIBDIR)/libyuris_kernel.so" \
	      "$(DESTDIR)$(VN_LIBDIR)/libsiglus_kernel.so" \
	      "$(DESTDIR)$(VN_LIBDIR)/libartemis_kernel.so" \
	      "$(DESTDIR)$(VN_LIBDIR)/yu-cli" \
	      "$(DESTDIR)$(VN_LIBDIR)/siglus_engine" \
	      "$(DESTDIR)$(VN_LIBDIR)/artemis-linux"

clean:
	rm -rf $(BUILD)
	$(MAKE) -C $(ROOT)/kernels/lune/sdl3 clean
	rm -rf $(ROOT)/kernels/advhd/build $(KRKR_DIR)/build-linux $(KRKR_DIR)/build-linux-exe $(KRKR_DIR)/third_party/plutovg/build
	rm -rf $(YURIS_DIR)/target $(SIGLUS_DIR)/target $(ARTEMIS_DIR)/build
