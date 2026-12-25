# vnrun for Nintendo Switch

Switch 版统一前端（launcher NRO）：浏览 SD 卡目录、按 `frontend/vnrun.c` 的同一套规则
识别六种内核（lune / advhd / krkr / yuris / siglus / artemis），再通过 libnx
`envSetNextLoad()` 链式启动对应的内核 NRO，并把识别到的目标路径作为 `argv[1]` 传入。

操作界面沿用 `kernels/krkr/cpp/environ/sdl3/switch_launcher.cpp`：1280x720 逻辑布局、
TV 自动缩放、libnx 手柄 + 触摸、右上角“设置”查看六个内核 NRO 状态。

## 产物与目录布局

`make switch`（或单独 `make vnrun-switch` / `make lune-switch` / ...）输出：

```
build/switch/
  vnrun.nro
  kernels/
    lune.nro      (已移植)
    advhd.nro     (已移植)
    krkr.nro      (在 krkrsdl3 原有 Switch 移植上构建，启用 NVK Vulkan + GL)
    siglus.nro    (在 siglus platform/switch 原有移植上构建，支持 argv 目标)
    artemis.nro   (新增 SDL3 GLES2 host + GLFW 兼容层)
    yuris.nro     (尚未移植，见下)
```

部署到 SD 卡时把 `build/switch/` 整个复制到 `sdmc:/switch/vnrun/`，即：

```
sdmc:/switch/vnrun/vnrun.nro
sdmc:/switch/vnrun/kernels/<id>.nro
```

从 hbmenu 启动 `vnrun.nro`（复制为 `vnrun-debug.nro` 即开启前端调试日志）。内核 NRO 的查找顺序：
`<vnrun.nro 所在目录>/kernels/<id>.nro`、`<所在目录>/<id>.nro`、
`sdmc:/switch/vnrun/kernels/<id>.nro`、`sdmc:/switch/vnrun/<id>.nro`、
`sdmc:/switch/<id>.nro`、`sdmc:/switch/<id>_switch.nro`，以及 krkr/siglus 的旧路径
（`sdmc:/switch/krkrsdl3.nro`、`sdmc:/switch/siglus_rs/siglus_switch.nro`）。

## 退出行为

内核 NRO 正常退出（游戏内脚本退出、HOME 关闭、窗口关闭）时会：

1. 保存必要状态（lune `sysdata_save()`、artemis `PersistSystemState()`、
   siglus `siglus_switch_engine_flush()` 全局存档）；
2. 通过 `envSetNextLoad()` 把下一个 NRO 指回 `vnrun.nro`
   （优先内核同目录 `../vnrun.nro`，其次 `sdmc:/switch/vnrun/`；
   debug 内核优先 `vnrun-debug.nro`；路径不包含 `..`）；
3. 完整执行 SDL / GL / 音频 / Rust 对象的析构清理后从 main 正常返回；
4. 退出钩子顺序由内核里的 `__appExit` 统一处理：`romfsExit` →
   `fsdevUnmountAll` → `fsExit` → `timeExit` → `hidExit` → `appletExit` →
   `smExit` →（有网络的）`socketExit`。

注意：不能跳过析构直接 `_exit()`，否则 SDL/音频等后台线程会在 loader 回收
NRO 地址空间后继续运行，表现为退出瞬间“由于发生错误，软件已关闭”。

## 构建依赖

1. devkitPro：`switch-dev`（devkitA64 + libnx + switch-cmake + switch-tools）。
2. Switch portlibs（装到 `/opt/devkitpro/portlibs/switch`）：
   - 官方包统一用 `dkp-pacman` 安装：`switch-ffmpeg switch-freetype switch-harfbuzz
     switch-libfribidi switch-libass switch-libpng switch-libjpeg-turbo switch-libwebp
     switch-libogg switch-libvorbis switch-libopus switch-opusfile switch-libexpat
     switch-liblzma switch-libvpx switch-libtheora switch-oniguruma switch-glm
     switch-zstd switch-zlib switch-bzip2 switch-dav1d` 等。
   - 无官方包的自编库可一键源码构建/安装：
     `make switch-portlibs`（`scripts/build_switch_portlibs.sh`，可用 `SKIP_MESA=1` 跳过 Docker 的 mesa）：
     **用普通用户执行，不要 `sudo make switch-portlibs`**——脚本在 `$HOME/switch-portlibs` 以当前用户编译，
     仅往 `/opt/devkitpro/portlibs/switch` 安装时自动调用 `sudo`（`VN_NO_SUDO=1` 则只做 stage）：
     - SDL3：`pdapandapda/SDL3-Switch` 分支 `feat/switch-vulkan-wsi` @ `b19c1ad`（上游 `SnepOMatic/develop/switch-sdl-3.4.0` + Switch Vulkan WSI `VK_NN_vi_surface`，静态库，启用 `SDL_VULKAN`/`SDL_RENDER_VULKAN`）
     - SDL3_ttf @ `878ed6c`、SDL3_image @ `d78dd65`（静态库）
     - mesa-switch：`pdapandapda/mesa-switch` 分支 `fix/switch-docker-nvk-rust-cross-rebased`
       @ `130dd565c8b`（上游 `danfromtico/mesa-switch` main 之上 rebase 的 Docker/NVK 修复）；
       OpenGL/EGL 由 `build-opengl.sh` 生成，NVK `libvulkan.a` 由 Docker `build-switch.sh` 生成
     - Switch 版 plutovg（`kernels/krkr/third_party/plutovg` 构建）与占位 `libglad.a`
3. siglus 内核额外需要 `rustup toolchain install nightly-2026-01-20 --component rust-src`。

Linux 与 Switch 共用本仓库：Linux 打包含 `make all`（+ `make install`），Switch 为
`make switch`（= `vnrun-switch` + `switch-kernels`，输出到 `build/switch/`）；
各内核的 Switch 适配修改已推送到对应 GitHub 远端（advhd-emu、lune-emu、artemis-compat、
krkrsdl3、krkrsdl3_build_nx、siglus_rs）。

## 已做的移植改动

- 前端：`frontend/switch/vnrun_switch.cpp` + `frontend/switch/Makefile`；
  构建入口 `scripts/build_vnrun_switch.sh`、顶层 `make vnrun-switch`。
- lune：`kernels/lune/sdl3/iconv_switch.c`（Switch 无 iconv 实现，内置 CP932/GBK/GB18030
  与 UTF-8/UTF-16LE 转换表）；字体候选加入 `romfs:/DroidSansFallback.ttf`；
  `scripts/build_lune_switch.sh`。
- advhd：`src/core/arc.cpp` 在 `__SWITCH__` 下用堆读取替代 mmap；
  `src/platform/iconv_switch.c` 同上；字体候选加入 romfs；Lua 5.3 去掉 `LUA_USE_POSIX`
  并以 `LLONG_MAX` 宏适配 newlib；`scripts/build_advhd_switch.sh`。
- krkr：复用仓库内 `NINTENDO_SWITCH` cmake 构建（GL + NVK Vulkan）；
  `scripts/build_krkr_switch.sh`。
- siglus：`platform/switch/runtime/source/main.c` 支持 `argv[1]` 指定游戏目录/
  `Scene.pck`（无参数时保持原固定路径行为）；`scripts/build_siglus_switch.sh`。
- artemis：`platform/switch/glfw_shim/`（GLFW 3.3 子集基于 SDL3 实现，含触摸/手柄到
  鼠标的映射）、`platform/switch/posix_shim.c`（pread/pipe/waitpid/execvp 桩）；
  `scripts/build_artemis_switch.sh`。

## 未完成

- **yuris**：引擎桌面 host 依赖 winit/wgpu/egui（`yu-host-desktop` 约 8.7k 行），
  Switch 需要基于 SDL3 + `yu-render/soft` 重写宿主并处理 Rust nightly build-std 与
  libc stat/dirent 补丁，尚未移植，因此没有 `yuris.nro`。前端的 yuris 识别与链式
  启动已就绪，放入 `yuris.nro` 即可使用。
- 单个大 NRO 静态集成六内核的方案未实施：krkr/siglus 体量与符号冲突风险过高，
  目前只验证并交付“启动器 NRO + 内核 NRO”形态。
