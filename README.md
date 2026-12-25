# vn-kernel —— 六个视觉小说模拟器内核统一启动器（lune / advhd / krkr / yuris / siglus / artemis）

把六套视觉小说运行时内核接入同一个统一前端 `vnrun`：前端识别游戏引擎、定位对应内核并调用，
游戏路径后的参数原样转发。前三个（lune / advhd / krkr）编译成进程内动态库；后三个
（yuris / siglus / artemis）原本是独立可执行程序，由一个同样导出统一 ABI 的薄包装动态库
`execv` 转发，对使用者和前端而言六者接口完全一致。

| 内核 id | 引擎 | 动态库 / 运行程序 | 来源 |
| --- | --- | --- | --- |
| `lune` | RUNE（ルネ）`.pac` 脚本引擎 | `liblune_kernel.so` | `kernels/lune`（lune-emu `91d23ca`） |
| `advhd` | AdvHD（WillPlus）`.arc`/`.ws2` 引擎 | `libadvhd_kernel.so` | `kernels/advhd`（advhd-emu `fd295a1` + 本地 14 提交） |
| `krkr` | KiriKiri（吉里吉里）`.xp3` 引擎 | `libkrkr_kernel.so` | `kernels/krkr`（krkrsdl3_build_nx `c10313f` + krkrsdl3 `nx-vulkan` `fb55bdf`） |
| `yuris` | YU-RIS `.ypf` 引擎 | `libyuris_kernel.so` → `yu-cli` | `kernels/yuris`（yuris-kernel `e249826` + yu-emote `a25a164`） |
| `siglus` | SiglusEngine / RealLive / AVG32 / UK2 | `libsiglus_kernel.so` → `siglus_engine` | `kernels/siglus`（siglus_rs `61bba30`） |
| `artemis` | Artemis Engine `.pfs` | `libartemis_kernel.so` → `artemis-linux` | `kernels/artemis`（artemis-compat `feat/linux-desktop-port` `b677722`） |

## 目录结构

```text
include/vn_kernel.h       统一内核 C ABI（vn_kernel_api / vn_kernel_get_api）
frontend/vnrun.c          统一前端：引擎识别、路径归一化、dlopen 内核并调用
wrappers/exec_kernel.c    独立运行程序内核的通用包装 .so（execv 转发，导出同一 ABI）
kernels/lune/             lune-emu 源码 + sdl3/kernel_entry.c（动态库入口）
kernels/advhd/            advhd-emu 源码 + src/kernel_entry.cpp（动态库入口）
kernels/krkr/             krkrsdl3 构建工程与 cpp/ 内核源码 + cpp/kernel/krkr_kernel_entry.cpp
kernels/yuris/            yuris-kernel（Rust workspace）+ yu-emote（其子模块内容）
kernels/siglus/           siglus_rs（Rust workspace）
kernels/artemis/          artemis-compat（C++/CMake，Linux 宿主 artemis-linux）
scripts/build_krkr.sh     krkr 构建脚本（shared / exe / both，系统依赖适配）
scripts/build_yuris.sh    yuris 构建脚本（cargo → yu-cli + 包装 .so）
scripts/build_siglus.sh   siglus 构建脚本（cargo → siglus_engine + 包装 .so）
scripts/build_artemis.sh  artemis 构建脚本（cmake → artemis-linux + 包装 .so）
scripts/sync_upstream.sh  从 GitHub 拉取全部上游更新（git subtree pull）
build/bin/vnrun           构建产物：统一前端（旁边带 Res/ 资源目录）
build/lib/lib*_kernel.so  构建产物：六个内核接口库（后三个旁带对应运行程序）
```

## 上游 GitHub 联动（git subtree）

本仓库通过 **git subtree** 直接链接以下 GitHub 上游（完整上游提交历史保留在提交图里）：

| remote | GitHub 仓库 | 分支 | 本仓库路径 | 内容 |
| --- | --- | --- | --- | --- |
| `lune` | `pdapandapda/lune-emu` | `main` | `kernels/lune` | RUNE（lune-emu） |
| `advhd` | `pdapandapda/advhd-emu` | `main` | `kernels/advhd` | AdvHD（advhd-emu） |
| `krkr` | `pdapandapda/krkrsdl3_build_nx` | `main` | `kernels/krkr` | KiriKiri 构建工程与资源 |
| `krkr-src` | `pdapandapda/krkrsdl3` | `nx-vulkan` | `kernels/krkr/cpp` | KiriKiri 内核源码 |
| `yuris` | `pdapandapda/yuris-kernel` | `master` | `kernels/yuris` | YU-RIS 内核 |
| `yu-emote` | `NotFaceGUI/yu-emote` | `feat/emote-runtime-serica` | `kernels/yuris/yu-emote` | yuris 子模块（E-mote 运行时，`a25a164`） |
| `siglus` | `pdapandapda/siglus_rs` | `main` | `kernels/siglus` | SiglusEngine / RealLive / AVG32 / UK2 |
| `artemis` | `pdapandapda/artemis-compat` | `feat/linux-desktop-port` | `kernels/artemis` | Artemis Engine 兼容运行时（Linux 桌面宿主分支） |

- 每个子树各有一次 `git subtree add` 合并提交；本仓库在内核目录里的适配作为后续普通提交叠在上游之上。
- `krkrsdl3_build_nx` 原始的 `cpp` 子模块指向不可访问的 `krkrsdl3/krkrsdl3`，改把 `pdapandapda/krkrsdl3`
  的 `nx-vulkan` 分支作为 `kernels/krkr/cpp` 子树纳入，并删除失效的 `.gitmodules`。
- `yuris-kernel` 上游声明的 `yu-emote` 子模块（`crates/yu-emote-host` 以路径依赖引用，构建必需）同样把
  其 pin 住的提交 `a25a164` 以 subtree 放入 `kernels/yuris/yu-emote`，并删除失效的 `.gitmodules`；
  仓库因此自包含，不需要 `git submodule update`。
- `advhd` 说明：GitHub 上的 `advhd-emu` `main` 停在 `fd295a1`，本地 `advhd-emu` 仓库领先 14 个提交
  （SDL3 迁移、patch 覆盖、存档/字号修复等）；本仓库 `kernels/advhd` 已叠加这 14 个提交与适配。
- 拉取上游更新：

  ```bash
  make sync-upstream                 # 依次拉取全部通道
  scripts/sync_upstream.sh lune      # 只同步指定通道: lune|advhd|krkr|krkr-src|yuris|yu-emote|siglus|artemis
  git remote -v                      # 查看已接上的上游远端
  # 单通道等价命令示例:
  git subtree pull --prefix=kernels/lune lune main -m "Sync upstream lune-emu main"
  ```
  有冲突按普通 git merge 解决（`git add` 后 `git commit`）。当前各子树对应的上游提交见上表。

## 架构

```text
vnrun <路径> [内核参数...]
  │  1. 识别引擎（文件后缀 / 目录特征文件 / 父目录子目录扫描）
  │  2. 定位并 dlopen(build/lib 或 $VN_KERNEL_DIR 或 /usr/local/lib/vn-kernel)
  │  3. 校验 vn_kernel_api.abi_version / id
  │  4. 调用 api->run([id, 归一化路径, 额外参数...])
  ▼
【进程内内核（C/C++）】
liblune_kernel.so   → lune_main(srp.pac, ...)
libadvhd_kernel.so  → advhd_main(gameDir, ...)
libkrkr_kernel.so   → SDL_EnterAppMainCallbacks(SDL_AppInit, ...)  （等价于 krkrsdl3 main）
【独立运行程序内核（exec 包装）】
libyuris_kernel.so  → execv(<libdir>/yu-cli,         <path> [参数...])
libsiglus_kernel.so → execv(<libdir>/siglus_engine,  <path> [参数...])
libartemis_kernel.so→ execv(<libdir>/artemis-linux,   <path> [参数...])
```

- 公共 ABI 见 `include/vn_kernel.h`：每个内核动态库只导出一个 C 符号 `vn_kernel_get_api()`，
  返回 `vn_kernel_api{ abi_version, id, name, description, run }`。
- 前三个内核以 `RTLD_LOCAL` 在进程内加载；`run()` 返回后不调用 `dlclose`，直接返回退出码结束进程
  （内核退出时已自行销毁 SDL 等全局状态，再卸载会重复析构）。
- 后三个内核使用 `wrappers/exec_kernel.c` 编译成同 ABI 的动态库：`run()` 定位与 `.so` 同目录的
  运行程序（可用 `VN_KERNEL_BIN_DIR` 覆盖）后 `execv`，游戏路径与全部额外参数原样转发，进程映像
  替换为对应运行时，退出码自然返回。三个运行程序按原样接受目录或原生归档文件：
  `yu-cli <目录|data.ypf>`、`siglus_engine <目录|Scene.pck>`、`artemis-linux <目录|root.pfs>`。
- 前三个内核的入口壳负责把前端给的路径归一化为原生参数：
  - `lune`：目录 → `srp.pac`（依次尝试 `srp.pac` / `GameData/srp.pac` / `game/srp.pac` / `Agrd.pac` / 首个 `*.pac`），
    再按 `lune <pac> [入口脚本] [参数...]` 调用原 `main()`（`main.c` 以 `-Dmain=lune_main` 编译）。
  - `advhd`：文件 → 其所在目录，按 `advhd-emu <gameDir> [选项...]` 调用原 `main()`（`main.cpp` 以 `-Dmain=advhd_main` 编译）。
  - `krkr`：目录 → `data.xp3`（或 `GameData/data.xp3`、首个 `*.xp3`），按
    `krkrsdl3 <data.xp3> [选项...]` 调用 `SDL_EnterAppMainCallbacks()`；
    `argv[0]` 传 `/proc/self/exe` 的真实路径（krkrsdl3 用它推导 `TVPNativeExeDir` 来找旁边的 `Res/`）。

### 引擎识别规则（`frontend/vnrun.c`）

- 直接传文件：
  - `.xp3` → krkr（`data.xp3` 100，其余 90）；
  - `.pac` → lune（`srp.pac` 95，`Agrd/Bgrd` 80，其余 65）；
  - `.arc`/`.ws2`/`.pna` → advhd（80）；
  - `.ypf` → yuris（`data.ypf` 100，其余 90）；
  - `.pck` → siglus（`Scene.pck` 100，其余 85）；
  - `.pfs` → artemis（`root.pfs` 100，其余 90）。
- 传目录：检查目录本身以及 `GameData/`、`game/`、`Game/`、`data/` 子目录，各引擎取最高分：
  - lune：有 `srp.pac` 且带 `Agrd/Bgrd.pac` 95，仅 `srp.pac` 85，仅 `Agrd/Bgrd.pac` 70，有 `mus.pac`+`se.pac` 55；
  - advhd：有 `ArcFileName.lua` 或 `AdvHD.arc` 95，任意 `*.arc` 80，任意 `*.ws2` 60；
  - krkr：有 `data.xp3` 95，任意 `*.xp3` 80；
  - yuris：有 `data.ypf` 95，任意 `*.ypf` 或 `pac/` 下任意 `*.ypf` 85；存在 `yscfg.dat` 时再 +5；
  - siglus：有 `Scene.pck` 95（同时有 `Gameexe.dat` 98），仅有 `Gameexe.dat`/`Gameexe.ini` 80；
  - artemis：有 `root.pfs` 95，任意 `*.pfs` 85。
- 多个特征同时命中时取最高分（例如 RUNE 的 `srp.pac` 95 优先于同目录杂项 `.ypf` 85）。
- 目录本身没有特征时向下扫描一层子目录：仅一个可识别游戏则自动选用；多个则列出候选并报错（退出码 3），
  由用户指定具体目录或 `-k <id>`。

## 构建

依赖（Ubuntu/Debian，aarch64 实测）：

```bash
sudo apt install build-essential cmake ninja-build pkg-config git \
  libsdl3-dev libsdl3-image-dev libsdl3-ttf-dev libavformat-dev libavcodec-dev \
  libavutil-dev libswscale-dev libswresample-dev libvorbisfile-dev libpng-dev \
  libfreetype-dev libjpeg-dev libturbojpeg0-dev libwebp-dev libopus-dev libopusfile-dev \
  libonig-dev libglm-dev libvulkan-dev libgl-dev libgles-dev \
  libglfw3-dev libegl-dev
# Rust 内核（yuris / siglus）另需 Rust 工具链（cargo + rustc，实测 1.100；edition 2024 需 >=1.85）
# 首次 cargo 构建需要能访问 crates.io（或已有本地 cargo 缓存）
```

```bash
make            # 统一前端 + 六个内核，输出到 build/（首次含两个 Rust 内核，耗时较长）
make frontend   # 只编 build/bin/vnrun（并部署 build/bin/Res）
make lune       # build/lib/liblune_kernel.so
make advhd      # build/lib/libadvhd_kernel.so
make krkr       # build/lib/libkrkr_kernel.so（首次约 3~5 分钟，之后增量）
make yuris      # build/lib/libyuris_kernel.so + yu-cli
make siglus     # build/lib/libsiglus_kernel.so + siglus_engine
make artemis    # build/lib/libartemis_kernel.so + artemis-linux
make krkr-exe   # 独立可执行版 kernels/krkr/build-linux-exe/krkrsdl3
make sync-upstream           # 从 GitHub 拉取全部上游更新（git subtree pull）
make install                 # 装到 /usr/local/bin/vnrun + /usr/local/bin/Res + /usr/local/lib/vn-kernel/
```

**权限约定：所有 `make` 目标都用普通用户执行，不要 `sudo make ...`**：
- 编译阶段（cargo/rustup、cmake、devkitA64）使用当前用户的环境与缓存；
- `make install` 只会在写入 `$(PREFIX)`（默认 `/usr/local`，不可写时）自动调用 `sudo`，
  不会让 Rust 构建变成 root 属主；
- `make switch-portlibs` 同理：构建在当前用户下完成，仅在往 `/opt/devkitpro/portlibs/switch`
  安装时自动 `sudo`（因此不要用 `sudo make switch-portlibs` 整体运行）；
- 想完全不用 sudo 时可用 `make install DESTDIR=/tmp/stage` 或 `PREFIX=$HOME/.local`，或设
  `VN_NO_SUDO=1` 让 portlibs 只落到 stage 目录。

- `install` 会把六个 `lib*_kernel.so` 以及 `yu-cli`、`siglus_engine`、`artemis-linux` 一并放进
  `/usr/local/lib/vn-kernel/`，包装库按自身所在目录找到对应运行程序。
- 若已有 Rust 构建缓存（例如之前单独构建过 kernels/yuris 或 kernels/siglus），可设 `CARGO_TARGET_DIR`
  指向该 target 目录；默认分别在 `kernels/yuris/target`、`kernels/siglus/target`。
- `make clean` 会清掉 build/ 与各内核构建目录（含两个 Rust target，体积较大）。

## 各内核单独编译（不经过 vnrun）

六个内核子树本身都是完整工程，可脱离统一前端单独编译成可执行文件：

| 内核 | 单独构建命令 | 产物 / 运行 |
| --- | --- | --- |
| lune | `make -C kernels/lune/sdl3` | `kernels/lune/sdl3/lune`、`lune-debug`；`lune <srp.pac> [入口脚本]`（直接传 `.pac` 文件，不是目录） |
| advhd | `cmake -S kernels/advhd -B kernels/advhd/build -DCMAKE_BUILD_TYPE=Release && cmake --build kernels/advhd/build -j` | `kernels/advhd/build/advhd-emu`（与 `libadvhd_kernel.so` 同构建目录）；`advhd-emu <游戏目录> [选项]` |
| krkr | `bash scripts/build_krkr.sh exe`（或 `make krkr-exe`） | `kernels/krkr/build-linux-exe/krkrsdl3`（CMake 自动把 `Res/` 拷到同目录）；`krkrsdl3 <data.xp3> [选项]` |
| yuris | `cd kernels/yuris && cargo build --release -p yu-cli`（或 `bash scripts/build_yuris.sh exe`） | `kernels/yuris/target/release/yu-cli`；`yu-cli <游戏目录\|data.ypf> [--mode headless\|desktop] [选项]`（直接传路径默认 desktop） |
| siglus | `cd kernels/siglus && cargo build --release -p siglus_scene_vm --bin siglus_engine`（或 `bash scripts/build_siglus.sh exe`） | `kernels/siglus/target/release/siglus_engine`；`siglus_engine <游戏目录\|Scene.pck> [--capture-png out.png ...]` |
| artemis | `bash scripts/build_artemis.sh exe`（或 `cmake -S kernels/artemis -B kernels/artemis/build -DCMAKE_BUILD_TYPE=Release && cmake --build kernels/artemis/build --target artemis-linux -j`） | `kernels/artemis/build/artemis-linux`；`artemis-linux <游戏目录\|root.pfs> [--os windows\|android] [--frames N] [--snapshot out.png@N]` |

- 只建动态库：lune `make -C kernels/lune/sdl3 liblune_kernel.so`；advhd `cmake --build kernels/advhd/build --target advhd_kernel`；krkr `bash scripts/build_krkr.sh`（`both` 两者都建）；yuris/siglus/artemis 默认模式即构建运行程序 + 包装 `.so`（`exe` 只建运行程序）。
- krkr 的系统依赖适配（`cmake/compat`、`third_party/plutovg`、共享 freetype、rpath）对独立可执行版同样生效，不需要 vcpkg / glad。
- 实测（dummy 驱动）：`kernels/lune/sdl3/lune <srp.pac>`（`SIM_SHOT`）→ 1,555,254 字节 BMP；
  `kernels/advhd/build/advhd-emu <Yukan> --autoplay --no-audio --duration 3 --shots` → 3 张 PNG；
  `cd kernels/krkr/build-linux-exe && ./krkrsdl3 <data.xp3> -offscreen -silent -frames=30 -render=software -dump=...` → 30 帧、PNG 30,677 字节，退出码 0（相对路径启动也可）。
- 各上游 GitHub 仓库本身仍是独立工程，可各自单独构建；本仓库子树与其提交一一对应，前三个仅叠加了适配提交，后三个上游源码零改动（仅剔除失效的 `.gitmodules` 并补入实际子模块内容）。

## 使用

```bash
vnrun --list                              # 列出六个内核与动态库状态
vnrun --probe "<游戏目录或文件>"           # 只打印识别结果（engine=... score=... target=...）
vnrun "<游戏目录>"                         # 自动识别并启动
vnrun -k advhd "<游戏目录>" --autoplay --no-audio   # 强制内核；路径后的参数原样转发给内核
vnrun -L ./build/lib "<dir>"              # 指定内核动态库目录（或设 VN_KERNEL_DIR）
```

示例（实测）：

```bash
vnrun "/mnt/E/PC/ルネ/冥刻学園受胎編"                  # → lune
vnrun "/mnt/E/PC/WillPlus/Yukan madam club"            # → advhd
vnrun "/mnt/E/KRKR/lilith/对魔忍阿莎姬完全版"          # → krkr（自动找 data.xp3）
vnrun "/mnt/E/PC/聖奴隷学園3"                          # → yuris（pac/*.ypf）
vnrun "/home/pda/Downloads/3603"                       # → siglus（Scene.pck）
vnrun "/mnt/E/PC/lilith/akunoonnakanbu"                # → artemis（root.pfs）
```

### 干净版 `vnrun` 与调试版 `vnrun-debug`

两个入口由同一份 `frontend/vnrun.c` 编译（`vnrun-debug` 带 `-DVNRUN_DEBUG=1`），
通过环境变量 `VN_DEBUG` 统一控制所有内核的诊断输出：

- `vnrun`（干净版）：默认 `VN_DEBUG=0`，自身不打印 `[vnrun] ...` 信息，内核也只保留
  警告/错误，不输出任何 info/debug/trace 调试信息；
- `vnrun-debug`（调试版）：默认 `VN_DEBUG=1`，同时导出各内核的详细开关
  （lune：`SIM_DEBUG=1`/`SIM_TRACE=1`，advhd/krkr/artemis 读取 `VN_DEBUG`，
  yuris：`YU_LOG=info`/`YURIS_DEBUG_MODE=1`，siglus：`RUST_LOG=info`），
  一次即可看到所有内核的调试日志，不再需要单独编 `lune-debug` 等；
- 普通 `vnrun` 也可用 `VN_DEBUG=1 vnrun ...` 临时开启同样的调试输出；
  需要更深日志时可在调用 `vnrun-debug` 前显式设置 `YU_LOG=debug` / `RUST_LOG=debug`；
- 各内核单独运行（不经过 vnrun）时未设置 `VN_DEBUG`，保持各自原有默认行为。

Switch NRO 同样用文件名后缀切换：保持原名（`lune.nro` / `advhd.nro` / `krkr.nro` /
`artemis.nro` / `siglus.nro` / `vnrun.nro`）为干净版；复制成
`lune-debug.nro`、`advhd-debug.nro`、`krkr-debug.nro`、`artemis-debug.nro`、
`siglus-debug.nro`、`vnrun-debug.nro` 后启动即自动打开对应内核（或前端）的调试日志，
无需另编调试版 NRO。`vnrun-debug.nro` 会优先加载同目录/kernels 下的 `<id>-debug.nro`，
找不到时退回普通内核 NRO 并把 `VN_DEBUG=1` 传给内核。

## 渲染后端与优先级（lune / advhd / krkr）

这三个内核自动选择渲染后端时使用同一优先级，并在失败时按同一顺序向下回退：

（后加入的 yuris / siglus / artemis 由各自运行时管理渲染后端，不经过下面这套 SDL/GL 选择：
`artemis-linux` 为 GLFW + EGL/GLES2；`siglus_rs` 基于 wgpu；`yuris-kernel` 支持 soft / wgpu 后端，选项见其内核 README。）

**Vulkan → OpenGL ES 3（`gles3`）→ OpenGL ES 2（`gles2`）→ OpenGL（`opengl`）→ 软件（`software`）**

| 内核 | 自动顺序 / 降级 | 强制指定 | 可选值（含别名） |
| --- | --- | --- | --- |
| lune | `vulkan → gles3 → gles2 → opengl → software` | `SIM_RENDERER=<name>`（或 `SDL_RENDER_DRIVER`） | `vulkan` `gles3` `gles2` `opengl` `software` |
| advhd | 同上 | `--renderer <name>` / `ADVHD_RENDERER` / `config.txt` `renderer=` | `vulkan`(`vk`) `gles3`(`opengles3`/`es3`) `gles2`(`opengles2`/`es2`) `opengl`(`gl`) `software`(`sw`/`cpu`) `auto`；`gles`/`opengles` 视为 `gles3` |
| krkr | 同上 | `-render=<name>` | `vulkan`(`vk`) `gles3`(`opengles3`/`es3`) `gles2`(`opengles2`/`es2`) `opengl`(`gl`/`gpu`) `software`(`sw`/`cpu`)；未知值记日志后走自动优先级 |

实现说明：

- **lune**：SDL3 `SDL_CreateRenderer`；`gles3`/`gles2` 设置 ES profile + 主版本 3/2 走 `opengles2` 驱动并校验实际上下文版本，`vulkan`/`opengl`/`software` 直接选驱动。
- **advhd**：SDL3 `SDL_CreateRenderer`；新增 `vulkan` 驱动作为首选，`gles3`/`gles2` 走 `opengles2` 驱动（ES 3.0 / 2.0 属性），`opengl` 为桌面 GL 驱动，`software` 为 SDL 软件渲染器。显式指定失败时从 `vulkan` 开始按优先级回退。
- **krkr**：不使用 SDL Renderer，而是自己的 `GLRenderBackend` 用同一份代码运行时切换三种 GL 配置（`USE_RENDER_GL=ON` 编译）：
  - `opengl`：桌面 OpenGL Core，按 3.3 Core → 3.1 Core → 3.0 依次尝试（Mali-G610/Panfrost 实际拿到 3.1 + GLSL 1.40，shader 自动选择 `#version 330 core` 或 `#version 140`）；
  - `gles3`：GLES 3.0 上下文，shader `#version 300 es`；
  - `gles2`：GLES 2.0 上下文，shader `#version 100`（attribute/varying/texture2D/gl_FragColor）；VAO 走 `GL_OES_vertex_array_object`（既无核心 VAO 也无 OES VAO 时判定该候选不可用并继续降级）；NPOT 纹理不做 mipmap（线性过滤），无 `GL_UNPACK_ROW_LENGTH` 时自行按行打包上传，深度附件改用 renderbuffer。
  - GL 函数表由 `cpp/core/render/backend/krkr_gl.{h,cpp}` 在上下文创建后运行时加载（`SDL_GL_GetProcAddress` → `eglGetProcAddress` / `glXGetProcAddress` / `dlsym`），不再依赖 glad。
  - `-render=` 指定的候选失败后，从该位置继续按优先级向下回退（如 `gles3` → `gles2` → `opengl` → `software`）；无 GL 的视频驱动（如 `SDL_VIDEODRIVER=dummy`）会自动落到 `software`。

## 各内核的适配改动

- **lune**（`kernels/lune/sdl3/`）：新增 `kernel_entry.c`；`Makefile` 增加 `liblune_kernel.so` 目标
  （全部源码 `-fPIC`，仅 `main.c` 以 `-Dmain=lune_main` 编译）。原 `lune` / `lune-debug` 可执行目标保持不变。
- **advhd**（`kernels/advhd/`）：新增 `src/kernel_entry.cpp`；`CMakeLists.txt` 增加 `advhd_kernel` SHARED 目标
  （`main=advhd_main` 编译定义，Lua 静态库开启 PIC）。原 `advhd-emu` 可执行目标保留。
  `src/platform/main.cpp` 渲染后端优先级改为 `vulkan → opengles3 → opengles2 → opengl → software`
  （新增 `vulkan` 驱动首选与别名 `vk`，支持 `--renderer` / `ADVHD_RENDERER` / `config.txt`）。
- **krkr**（`kernels/krkr/`）：源码为 krkrsdl3 `nx-vulkan` 分支（`fb55bdf`，对应
  `krkrsdl3_build_nx` 的 `cpp` 子模块）。改动：
  1. 新增 `BUILD_SHARED_KERNEL` 选项：Linux 下改为构建 `libkrkr_kernel.so`，排除 `sdl3_entry.cpp`，
     加入 `cpp/kernel/krkr_kernel_entry.cpp`，输出名 `krkr_kernel`；
  2. 系统依赖适配（不再需要 vcpkg）：`cmake/compat/` 提供 `FindFFMPEG.cmake`、`JPEGConfig.cmake`、
     `libjpeg-turboConfig.cmake`、`VorbisConfig.cmake`、`OpusConfig.cmake`、`OpusFileConfig.cmake`；
     `third_party/plutovg`（静态构建，脚本自动编译）；`third_party/turbojpeg/turbojpeg.h`（对应系统 `libturbojpeg.so.0`）；
     开启 `USE_RENDER_GL=ON`（Vulkan + OpenGL/GLES3/GLES2 + 软件渲染），GL 入口改为运行时加载，不依赖 glad；
  3. `cpp/core/render/backend/krkr_gl.{h,cpp}` + `GLRenderBackend.{h,cpp}` + `sdl3_app.cpp`：新增运行时 GL/GLES3/GLES2
     分发与三种配置的 `GLRenderBackend`（shader 运行时生成，桌面 330 core/140、ES 3.0 300 es、ES 2.0 100；VAO、深度
     renderbuffer、像素上传、mipmap 按配置适配；EBO 索引改 `GL_UNSIGNED_SHORT`，混合方程统一用 `glBlendEquationSeparate`）；
     `-render=` 支持 `vulkan|gles3|gles2|opengl|software`，GL 上下文按 3.3→3.1→3.0 / ES 3.0 / ES 2.0 创建，并加入窗口→上下文→
     后端的候选降级循环；
  4. `cmake_main.txt`：Linux 目标（共享库与独立可执行文件）均写 `-Wl,-rpath,/usr/lib/aarch64-linux-gnu`，
     避免加载 `/usr/local/lib` 下同名旧 `libSDL3.so.0`（该库无渲染支持）；强制 `FREETYPE_LIBRARY` 使用系统共享库
     （`/usr/local/lib/libfreetype.a` 非 PIC，无法链进 `.so`）；
  5. `sdl3_app.cpp` 修复：把 `TVPAutoTestSetup()` 从 `TVPParseArguments()` 之前移到之后
     （该分支原顺序导致 `-offscreen/-silent/-frames/-dump` 全部不生效，帧预算不退出）。
     入口壳在遇到 `-silent` 时提前设 `SDL_AUDIODRIVER=dummy`；
  6. `cpp/core/utils/TVPSettings.cpp`：Linux 下用 `/proc/self/exe` 的真实路径填 `TVPNativeExeName`，
     独立可执行版以相对路径（`./krkrsdl3`）启动时也能正确定位 `Res/`，不再报 `Not supported media type ""`；
  7. `cpp/core/utils/TVPSettings.cpp`：`-render=` 解析与自动选择改为统一优先级
     `vulkan → gles3 → gles2 → opengl → software`（保留 metal/d3d 平台后端优先与 aliases）。

- **yuris / siglus / artemis**（`kernels/yuris`、`kernels/siglus`、`kernels/artemis`）：上游源码零修改。
  - 统一通过 `wrappers/exec_kernel.c` 生成 `libyuris_kernel.so` / `libsiglus_kernel.so` / `libartemis_kernel.so`；
    三者导出与进程内内核相同的 `vn_kernel_get_api()`，`run()` 解析 `.so` 同目录的运行程序并 `execv`
    （找不到时可用 `VN_KERNEL_BIN_DIR` 指定），转发 `[游戏路径, 额外参数...]`。
  - `scripts/build_yuris.sh` / `build_siglus.sh` 调 `cargo build --release --locked`（产物 `yu-cli` / `siglus_engine`），
    并复制到 `build/lib/`；`scripts/build_artemis.sh` 调 CMake 构建 `artemis-linux` 目标并复制到 `build/lib/`。
  - `yuris-kernel` 的必需子模块 `yu-emote` 以 subtree 形式随仓库携带（`kernels/yuris/yu-emote`）。

各内核原有文档：`kernels/lune/README.md`、`kernels/advhd/README.md`、`kernels/krkr/README.md`、
`kernels/yuris/README.md`、`kernels/siglus/README.md`、`kernels/artemis/README.md`
（以及 `kernels/lune/sdl3/README.md` 的逐版本开发记录）。许可证沿用各内核原仓库。

## 验证记录（OrangePi 5 Ultra / RK3588，SDL3 3.4.2）

测试使用临时符号链接目录指向真实游戏数据，避免改动原游戏目录的存档；显示/音频用 dummy 驱动。

| 内核 | 测试游戏 | 命令要点 | 结果 |
| --- | --- | --- | --- |
| lune | 冥刻学園受胎編 | `SIM_SHOT=... SIM_SHOT_DELAY=1500 vnrun <dir>` | 加载 `liblune_kernel.so`，`[render] backend=software`，写出 960×540 24-bit BMP（1,555,254 字节），画面为游戏免责声明页，退出码 0 |
| advhd | Yukan madam club（汉化） | `vnrun <dir> --autoplay --no-audio --duration 5 --shots <dir>` | `vm` 加载 `start/mainmenu`，`[host] title menu ready (1.19s)`，写出 5 张 1024×768 PNG，画面为中文标题界面，退出码 0 |
| krkr | 对魔忍阿莎姬完全版 | `vnrun <dir> -offscreen -silent -frames=60 -render=software -dump=<png>` | 加载 `data.xp3`（3121 文件），跑满 60 帧（约 1.3s）正常退出，PNG 800×600 为启动审查画面，退出码 0 |
| yuris | 聖奴隷学園3（pac/*.ypf） | `vnrun <dir> --mode headless --frames 5 --shot <png>` | 加载 `libyuris_kernel.so` → `yu-cli`（`engine: backend=soft ... data=packed:.../pac/BSV.ypf`），写出 1,152,317 字节 PNG，与独立 `yu-cli` 同参输出 MD5 一致（`4647fb27…`），退出码 0 |
| siglus | 3603（SiglusEngine，`Scene.pck`） | `vnrun <dir> --capture-png <png> --capture-after-frames 20 --exit-after-capture` | 加载 `libsiglus_kernel.so` → `siglus_engine`，20 帧后写出 120,897 字节 PNG，与独立 `siglus_engine` 输出 MD5 一致（`c3014c94…`），退出码 0 |
| artemis | lilith/akunoonnakanbu（`root.pfs`） | `vnrun <dir> --save-dir <dir> --frames 30 --snapshot <png>@30` | 加载 `libartemis_kernel.so` → `artemis-linux`（GLFW/EGL/GLES2），30 帧写出 PNG（55–62 KB，Lilith logo 启动页），日志 `acceptance completed_frame=30 ... exit_code=0`，退出码 0 |

识别验证：

- `vnrun --probe`：`冥刻学園受胎編` → `engine=lune score=95`；`Yukan madam club` → `engine=advhd score=95`；
  `对魔忍阿莎姬完全版` → `engine=krkr score=95`；`.../srp.pac` → `lune 95`；`.../data.xp3` → `krkr 100`。
- 多游戏父目录（`/mnt/E/PC/WillPlus`、`/mnt/E/KRKR`）会列出全部候选并返回退出码 3，不会随意挑一个。
- `vnrun -l` 列出六个内核及各自动态库绝对路径；`vnrun -L build/lib ...` 可从任意工作目录运行。
- 新增三个内核识别：`聖奴隷学園3` → `engine=yuris score=90`（`pac/*.ypf` + `yscfg.dat`）；`siglus_3603` → `engine=siglus score=98`（`Scene.pck` 95 + `Gameexe.dat`），`Scene.pck` 文件 100；`artemis_aku` → `engine=artemis score=95`（`root.pfs`），`root.pfs` 文件 100；`.ypf/.pck/.pfs` 文件路径同样可识别。
- `make` 无改动时直接返回「无需做任何事」；`make install DESTDIR=/tmp/vn-install-test` 布局含 `bin/vnrun`、`bin/Res/` 与 `lib/vn-kernel/` 下 6 个 `.so` + `yu-cli` + `siglus_engine` + `artemis-linux`，用 `VN_KERNEL_DIR` 指向暂存目录启动 artemis 仍能由包装库找到同目录运行程序（退出码 0）。
- 新前端改动后回归旧三内核：lune（X11，`SIM_SHOT`）1,555,254 字节 BMP、`backend=vulkan`；advhd（Yukan，`--autoplay --no-audio --duration 2 --no-typewriter --shots`）3 张 PNG；krkr（`-frames=30 -render=software`）PNG 31,083 字节；均退出码 0。

渲染后端实测（X11 真实显示，Mesa 26.3.2 / Panfrost Mali-G610；SDL X11 视频驱动下 GLX/EGL 均可用）：

- 自动优先级（不传渲染参数）：lune → `[render] backend=vulkan`；advhd → `renderer: vulkan (vulkan)`；krkr → `Selected Render: vulkan` / `[render] backend=vulkan`。
- lune 强制 `SIM_RENDERER=vulkan|gles3|gles2|opengl|software`：5 种全部退出码 0，均写出 1,555,254 字节 BMP；gles3/gles2 走 SDL `opengles2` 驱动（`backend=gles3/gles2 (opengles2)`），opengl 走 `opengl`。
- advhd 强制 `--renderer auto|vulkan|gles3|gles2|opengl|software`（`--autoplay --duration 2 --no-typewriter --shots`）：5 种全部退出码 0、各 3 张 1280×720 PNG；日志分别为 `renderer: vulkan (vulkan)`、`opengles2 (OpenGL ES 3.1 Mesa)`、`opengles2 (OpenGL ES 3.1 Mesa)`、`opengl (3.1 Mesa)`、`software (software)`。
- krkr 强制 `-render=vulkan|gles3|gles2|opengl|software`（`-offscreen -silent -frames=N -render=<r> -dump=<png>`）：5 种全部退出码 0，无 shader/FBO 报错；420 帧截图 5 种后端 MD5 完全一致（`14012c73…`，33,398 字节 PNG）；1300 帧（标题画面，含文字/CG）vulkan / gles2 / opengl 截图 MD5 完全一致（`61e9d9fb…`，666,162 字节 PNG）；opengl 实际 `3.1 Mesa + GLSL 1.40`，gles3/gles2 实际 `OpenGL ES 3.1 + GLSL ES 3.10`，日志确认 `[GL] loaded ... entry points` 与 `OpenGL Profile: gles3/gles2/opengl`。
- krkr 自动在 `SDL_VIDEODRIVER=dummy` 下：依次输出 `Render backend 'vulkan/gles3/gles2/opengl' unavailable, trying next`，落到 `SWRender Backend: software`、`[render] backend=software`，仍正常出图（33,104 字节 PNG），验证回退顺序。

## 已知限制

- krkr 的 `opengl` 需要 OpenGL ≥ 3.0 Core（Mali-G610/Panfrost 实测 3.1 + GLSL 1.40；3.3 Core 会回退到 3.1/3.0）；`gles2` 依赖 `GL_OES_vertex_array_object`（或核心 VAO），两者都无时该候选会被跳过并继续降级；GLES2 下 NPOT 纹理不做 mipmap（线性过滤）。`SDL_VIDEODRIVER=dummy` 等无 GL 的视频驱动只能落 `software`。
- krkr 的 GL 后端在运行时加载入口（`SDL_GL_GetProcAddress` 为主，`dlopen("libEGL.so.1"/"libGL.so.1")` 兜底），Linux 上使用的 `libEGL`/`libGL`/`libGLESv2` 由 SDL3 的视频驱动负责加载；Switch/Android 的其它平台入口未改写（仅 Linux 实测）。
- krkr 源码取自 `nx-vulkan` 分支（`fb55bdf`）；若之后换用其它分支，可能需要重新核对 `krkr_kernel_entry.cpp` 与
  `sdl3_app.cpp` 中的两处入口/初始化顺序适配。
- lune / advhd / krkr 在 `vnrun` 进程内共享 SDL3；yuris / siglus / artemis 由包装库 `execv` 替换为独立进程。一次只运行一个内核；不支持在同一进程内切换内核。
- yuris / siglus / artemis 的包装 `.so` 必须与对应运行程序放在同一目录（`build/lib/` 或安装后的 `/usr/local/lib/vn-kernel/`），否则可用 `VN_KERNEL_BIN_DIR` 指定可执行文件目录。
- 两个 Rust 内核首次编译耗时较长（实测并行缓存重建各约 14–16 分钟，LTO + `codegen-units=1`）；`make clean` 会删除 `kernels/yuris/target`、`kernels/siglus/target`，之后需重编。
- yuris / siglus / artemis 的运行时需要图形环境：yuris 默认 desktop 模式（可传 `--mode headless --frames N --shot out.png` 无窗口运行）；siglus_engine 基于 winit 需要 X11/Wayland 显示；artemis-linux 需要 GLFW + EGL/GLES2（`ARTC_GLFW_PLATFORM=x11|wayland`）。artemis 的 `--frames` 与 `--exit-at-frame` 只能二选一，`--snapshot` 输出文件必须尚不存在。
- 动态库查找顺序：`--libdir` → `$VN_KERNEL_DIR` → `<exe>/../lib` → `<exe>/lib` → `<exe>` → `/usr/local/lib/vn-kernel`。
- `vnrun` 的 `-k/--kernel`、`-p/--probe`、`-L/--libdir` 必须写在游戏路径之前；路径之后的参数全部原样传给内核。
- krkr 的 `Res/`（DroidSansFallback.ttf、default.cur）必须与 `vnrun` 可执行文件同目录：`make` 会自动复制到
  `build/bin/Res`，`make install` 安装到 `/usr/local/bin/Res`。
