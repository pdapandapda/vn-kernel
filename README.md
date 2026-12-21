# vn-kernel —— lune / advhd / krkr 三内核统一启动器

把三套视觉小说模拟器内核编译成独立的动态库（`.so`），由同一个统一前端 `vnrun` 负责识别游戏引擎、
`dlopen()` 对应内核并调用。三套内核各自保持原有功能与代码，只增加一层极薄的导出壳。

| 内核 id | 引擎 | 动态库 | 来源 |
| --- | --- | --- | --- |
| `lune` | RUNE（ルネ）`.pac` 脚本引擎 | `liblune_kernel.so` | 本仓库 `kernels/lune`（lune-emu `9cd963a`） |
| `advhd` | AdvHD（WillPlus）`.arc`/`.ws2` 引擎 | `libadvhd_kernel.so` | 本仓库 `kernels/advhd`（advhd-emu `16f90ad`） |
| `krkr` | KiriKiri（吉里吉里）`.xp3` 引擎 | `libkrkr_kernel.so` | 本仓库 `kernels/krkr`（krkrsdl3_build_nx + krkrsdl3 `nx-vulkan` `fb55bdf`） |

## 目录结构

```text
include/vn_kernel.h       统一内核 C ABI（vn_kernel_api / vn_kernel_get_api）
frontend/vnrun.c          统一前端：引擎识别、路径归一化、dlopen 内核并调用
kernels/lune/             lune-emu 源码 + sdl3/kernel_entry.c（动态库入口）
kernels/advhd/            advhd-emu 源码 + src/kernel_entry.cpp（动态库入口）
kernels/krkr/             krkrsdl3 构建工程与 cpp/ 内核源码 + cpp/kernel/krkr_kernel_entry.cpp
scripts/build_krkr.sh     krkr 内核的 Linux 构建脚本（shared / exe / both，系统依赖适配）
scripts/sync_upstream.sh  从 GitHub 拉取三个仓库的上游更新（git subtree pull）
build/bin/vnrun           构建产物：统一前端（旁边带 Res/ 资源目录）
build/lib/lib*_kernel.so  构建产物：三个内核动态库
```

## 上游 GitHub 联动（git subtree）

本仓库不是三份源码快照，而是通过 **git subtree** 直接链接三个 GitHub 仓库（共四个远端分支）：

| remote | GitHub 仓库 | 分支 | 本仓库路径 | 内容 |
| --- | --- | --- | --- | --- |
| `lune` | `pdapandapda/lune-emu` | `main` | `kernels/lune` | RUNE（lune-emu） |
| `advhd` | `pdapandapda/advhd-emu` | `main` | `kernels/advhd` | AdvHD（advhd-emu） |
| `krkr` | `pdapandapda/krkrsdl3_build_nx` | `main` | `kernels/krkr` | KiriKiri 构建工程与资源 |
| `krkr-src` | `pdapandapda/krkrsdl3` | `nx-vulkan` | `kernels/krkr/cpp` | KiriKiri 内核源码 |

- 上游历史完整保留在提交图里（每个子树各有一次 `git subtree add` 合并提交），本仓库在内核目录里的适配
  （`kernel_entry.*`、CMake/Makefile 改动、`cmake/compat`、`third_party/plutovg` 等）作为后续普通提交叠在上游之上。
- `krkrsdl3_build_nx` 原始的 `cpp` 子模块指向已不可访问的 `krkrsdl3/krkrsdl3`，这里改为把
  `pdapandapda/krkrsdl3` 的 `nx-vulkan` 分支作为 `kernels/krkr/cpp` 子树直接纳入同一个仓库，并删除了
  `kernels/krkr/.gitmodules`。
- `advhd` 说明：GitHub 上的 `advhd-emu` `main` 停在 `fd295a1`，本地 `advhd-emu` 仓库还有 14 个未推送提交
  （SDL3 迁移、patch 覆盖、存档/字号修复等）；本仓库 `kernels/advhd` 已叠加这 14 个提交的内容与
  `kernel_entry.cpp`。如需让上游也同步，请在原 `advhd-emu` 仓库执行 `git push origin main`。
- 拉取上游更新：

  ```bash
  make sync-upstream                 # 依次拉取全部四个通道（等价于 scripts/sync_upstream.sh）
  scripts/sync_upstream.sh lune      # 只同步指定通道: lune | advhd | krkr | krkr-src
  git remote -v                      # 查看已接上的三个 GitHub 仓库
  # 单通道等价命令示例:
  git subtree pull --prefix=kernels/lune lune main -m "Sync upstream lune-emu main"
  ```

  有冲突时按普通 git merge 解决（`git add` 后 `git commit`）。当前四个子树均与 GitHub 当日最新提交一致
  （lune `9cd963a`、advhd `fd295a1` + 本地 14 提交、krkr `c10313f`、krkr-src `fb55bdf`）。

## 架构

```text
vnrun <路径> [内核参数...]
  │  1. 识别引擎（文件后缀 / 目录特征文件 / 父目录子目录扫描）
  │  2. 定位并 dlopen(build/lib 或 $VN_KERNEL_DIR 或 /usr/local/lib/vn-kernel)
  │  3. 校验 vn_kernel_api.abi_version / id
  │  4. 调用 api->run([id, 归一化路径, 额外参数...])
  ▼
liblune_kernel.so   → lune_main(srp.pac, ...)
libadvhd_kernel.so  → advhd_main(gameDir, ...)
libkrkr_kernel.so   → SDL_EnterAppMainCallbacks(SDL_AppInit, ...)  （等价于 krkrsdl3 main）
```

- 公共 ABI 见 `include/vn_kernel.h`：每个内核只导出一个 C 符号 `vn_kernel_get_api()`，
  返回 `vn_kernel_api{ abi_version, id, name, description, run }`。
- 前端以 `RTLD_LOCAL` 加载内核，一次进程只加载一个内核；`run()` 返回后不调用 `dlclose`，
  直接返回退出码结束进程（内核退出时已自行销毁 SDL 等全局状态，再卸载会重复析构）。
- 每个内核的入口壳负责把前端给的路径归一化为它原本期望的参数：
  - `lune`：目录 → `srp.pac`（依次尝试 `srp.pac` / `GameData/srp.pac` / `game/srp.pac` / `Agrd.pac` / 首个 `*.pac`），
    再按 `lune <pac> [入口脚本] [参数...]` 调用原 `main()`（`main.c` 以 `-Dmain=lune_main` 编译）。
  - `advhd`：文件 → 其所在目录，按 `advhd-emu <gameDir> [选项...]` 调用原 `main()`
    （`main.cpp` 以 `-Dmain=advhd_main` 编译）。
  - `krkr`：目录 → `data.xp3`（或 `GameData/data.xp3`、首个 `*.xp3`），按
    `krkrsdl3 <data.xp3> [选项...]` 调用 `SDL_EnterAppMainCallbacks()`；
    `argv[0]` 传 `/proc/self/exe` 的真实路径（krkrsdl3 用它推导 `TVPNativeExeDir` 来找旁边的 `Res/`）。

### 引擎识别规则（`frontend/vnrun.c`）

- 直接传文件：`.xp3` → krkr（`data.xp3` 100 分，其余 90）；`.pac` → lune（`srp.pac` 95，
  `Agrd/Bgrd` 80，其余 65）；`.arc`/`.ws2`/`.pna` → advhd（80）。
- 传目录：检查目录本身以及 `GameData/`、`game/`、`Game/`、`data/` 子目录：
  - lune：有 `srp.pac` 且带 `Agrd/Bgrd.pac` 95，仅 `srp.pac` 85，仅 `Agrd/Bgrd.pac` 70，有 `mus.pac`+`se.pac` 55；
  - advhd：有 `ArcFileName.lua` 或 `AdvHD.arc` 95，任意 `*.arc` 80，任意 `*.ws2` 60；
  - krkr：有 `data.xp3` 95，任意 `*.xp3` 80。
- 目录本身没有特征时向下扫描一层子目录：仅一个可识别游戏则自动选用；多个则列出候选并报错（退出码 3），
  由用户指定具体目录或 `-k <id>`。

## 构建

依赖（Ubuntu/Debian，aarch64 实测）：

```bash
sudo apt install build-essential cmake ninja-build pkg-config git \
  libsdl3-dev libsdl3-image-dev libsdl3-ttf-dev libavformat-dev libavcodec-dev \
  libavutil-dev libswscale-dev libswresample-dev libvorbisfile-dev libpng-dev \
  libfreetype-dev libjpeg-dev libturbojpeg0-dev libwebp-dev libopus-dev libopusfile-dev \
  libonig-dev libglm-dev libvulkan-dev libgl-dev
```

```bash
make            # 统一前端 + 三个内核动态库，输出到 build/
make frontend   # 只编 build/bin/vnrun（并部署 build/bin/Res）
make lune       # build/lib/liblune_kernel.so
make advhd      # build/lib/libadvhd_kernel.so
make krkr       # build/lib/libkrkr_kernel.so（首次约 3~5 分钟，之后增量）
make krkr-exe   # 独立可执行版 kernels/krkr/build-linux-exe/krkrsdl3
make sync-upstream           # 从 GitHub 拉取三个仓库的上游更新（git subtree pull）
sudo make install            # 装到 /usr/local/bin/vnrun + /usr/local/bin/Res + /usr/local/lib/vn-kernel/
```

## 各内核单独编译（不经过 vnrun）

三个内核子树本身都是完整工程，可脱离统一前端单独编译成可执行文件：

| 内核 | 单独构建命令 | 产物 / 运行 |
| --- | --- | --- |
| lune | `make -C kernels/lune/sdl3` | `kernels/lune/sdl3/lune`、`lune-debug`；`lune <srp.pac> [入口脚本]`（直接传 `.pac` 文件，不是目录） |
| advhd | `cmake -S kernels/advhd -B kernels/advhd/build -DCMAKE_BUILD_TYPE=Release && cmake --build kernels/advhd/build -j` | `kernels/advhd/build/advhd-emu`（与 `libadvhd_kernel.so` 同构建目录）；`advhd-emu <游戏目录> [选项]` |
| krkr | `bash scripts/build_krkr.sh exe`（或 `make krkr-exe`） | `kernels/krkr/build-linux-exe/krkrsdl3`（CMake 自动把 `Res/` 拷到同目录）；`krkrsdl3 <data.xp3> [选项]` |

- 只建动态库：lune `make -C kernels/lune/sdl3 liblune_kernel.so`；advhd `cmake --build kernels/advhd/build --target advhd_kernel`；krkr `bash scripts/build_krkr.sh`（`both` 两者都建）。
- krkr 的系统依赖适配（`cmake/compat`、`third_party/plutovg`、共享 freetype、rpath）对独立可执行版同样生效，不需要 vcpkg / glad。
- 实测（dummy 驱动）：`kernels/lune/sdl3/lune <srp.pac>`（`SIM_SHOT`）→ 1,555,254 字节 BMP；
  `kernels/advhd/build/advhd-emu <Yukan> --autoplay --no-audio --duration 3 --shots` → 3 张 PNG；
  `cd kernels/krkr/build-linux-exe && ./krkrsdl3 <data.xp3> -offscreen -silent -frames=30 -render=software -dump=...` → 30 帧、PNG 30,677 字节，退出码 0（相对路径启动也可）。
- 三个上游 GitHub 仓库本身仍是独立工程，可各自单独构建；本仓库子树与其提交一一对应，仅叠加了适配提交。

## 使用

```bash
vnrun --list                              # 列出内核与动态库状态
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
```

## 各内核的适配改动

- **lune**（`kernels/lune/sdl3/`）：新增 `kernel_entry.c`；`Makefile` 增加 `liblune_kernel.so` 目标
  （全部源码 `-fPIC`，仅 `main.c` 以 `-Dmain=lune_main` 编译）。原 `lune` / `lune-debug` 可执行目标保持不变。
- **advhd**（`kernels/advhd/`）：新增 `src/kernel_entry.cpp`；`CMakeLists.txt` 增加 `advhd_kernel` SHARED 目标
  （`main=advhd_main` 编译定义，Lua 静态库开启 PIC）。原 `advhd-emu` 可执行目标保留。
- **krkr**（`kernels/krkr/`）：源码为 krkrsdl3 `nx-vulkan` 分支（`fb55bdf`，对应
  `krkrsdl3_build_nx` 的 `cpp` 子模块）。改动：
  1. 新增 `BUILD_SHARED_KERNEL` 选项：Linux 下改为构建 `libkrkr_kernel.so`，排除 `sdl3_entry.cpp`，
     加入 `cpp/kernel/krkr_kernel_entry.cpp`，输出名 `krkr_kernel`；
  2. 系统依赖适配（不再需要 vcpkg）：`cmake/compat/` 提供 `FindFFMPEG.cmake`、`JPEGConfig.cmake`、
     `libjpeg-turboConfig.cmake`、`VorbisConfig.cmake`、`OpusConfig.cmake`、`OpusFileConfig.cmake`；
     `third_party/plutovg`（静态构建，脚本自动编译）；`third_party/turbojpeg/turbojpeg.h`（对应系统 `libturbojpeg.so.0`）；
     关闭 OpenGL 后端（`USE_RENDER_GL=OFF`，使用 Vulkan + 软件渲染），不依赖 glad；
  3. `sdl3_app.cpp`：关闭 OpenGL 后端时补 `#include <GL/gl.h>`（FPS 覆盖层仍引用 GL 1.1 符号）；
  4. `cmake_main.txt`：Linux 目标（共享库与独立可执行文件）均写 `-Wl,-rpath,/usr/lib/aarch64-linux-gnu`，
     避免加载 `/usr/local/lib` 下同名旧 `libSDL3.so.0`（该库无渲染支持）；强制 `FREETYPE_LIBRARY` 使用系统共享库
     （`/usr/local/lib/libfreetype.a` 非 PIC，无法链进 `.so`）；
  5. `sdl3_app.cpp` 修复：把 `TVPAutoTestSetup()` 从 `TVPParseArguments()` 之前移到之后
     （该分支原顺序导致 `-offscreen/-silent/-frames/-dump` 全部不生效，帧预算不退出）。
     入口壳在遇到 `-silent` 时提前设 `SDL_AUDIODRIVER=dummy`；
  6. `cpp/core/utils/TVPSettings.cpp`：Linux 下用 `/proc/self/exe` 的真实路径填 `TVPNativeExeName`，
     独立可执行版以相对路径（`./krkrsdl3`）启动时也能正确定位 `Res/`，不再报 `Not supported media type ""`。

各内核原有文档：`kernels/lune/README.md`、`kernels/advhd/README.md`、`kernels/krkr/README.md`
（以及 `kernels/lune/sdl3/README.md` 的逐版本开发记录）。许可证沿用各内核原仓库。

## 验证记录（OrangePi 5 Ultra / RK3588，SDL3 3.4.2）

测试使用临时符号链接目录指向真实游戏数据，避免改动原游戏目录的存档；显示/音频用 dummy 驱动。

| 内核 | 测试游戏 | 命令要点 | 结果 |
| --- | --- | --- | --- |
| lune | 冥刻学園受胎編 | `SIM_SHOT=... SIM_SHOT_DELAY=1500 vnrun <dir>` | 加载 `liblune_kernel.so`，`[render] backend=software`，写出 960×540 24-bit BMP（1,555,254 字节），画面为游戏免责声明页，退出码 0 |
| advhd | Yukan madam club（汉化） | `vnrun <dir> --autoplay --no-audio --duration 5 --shots <dir>` | `vm` 加载 `start/mainmenu`，`[host] title menu ready (1.19s)`，写出 5 张 1024×768 PNG，画面为中文标题界面，退出码 0 |
| krkr | 对魔忍阿莎姬完全版 | `vnrun <dir> -offscreen -silent -frames=60 -render=software -dump=<png>` | 加载 `data.xp3`（3121 文件），跑满 60 帧（约 1.3s）正常退出，PNG 800×600 为启动审查画面，退出码 0 |

识别验证：

- `vnrun --probe`：`冥刻学園受胎編` → `engine=lune score=95`；`Yukan madam club` → `engine=advhd score=95`；
  `对魔忍阿莎姬完全版` → `engine=krkr score=95`；`.../srp.pac` → `lune 95`；`.../data.xp3` → `krkr 100`。
- 多游戏父目录（`/mnt/E/PC/WillPlus`、`/mnt/E/KRKR`）会列出全部候选并返回退出码 3，不会随意挑一个。
- `vnrun -l` 列出三个内核及各自动态库绝对路径；`vnrun -L build/lib ...` 可从任意工作目录运行。

## 已知限制

- krkr 内核只编了 Vulkan 与 software 渲染后端（`USE_RENDER_GL=OFF`，未引入 glad）；需要 OpenGL 后端时可另行接入 glad 后开启。
- krkr 源码取自 `nx-vulkan` 分支（`fb55bdf`）；若之后换用其它分支，可能需要重新核对 `krkr_kernel_entry.cpp` 与
  `sdl3_app.cpp` 中的两处入口/初始化顺序适配。
- 三个内核共享同一进程的 SDL3，一次只加载一个内核；不支持在同一进程内切换内核。
- 动态库查找顺序：`--libdir` → `$VN_KERNEL_DIR` → `<exe>/../lib` → `<exe>/lib` → `<exe>` → `/usr/local/lib/vn-kernel`。
- `vnrun` 的 `-k/--kernel`、`-p/--probe`、`-L/--libdir` 必须写在游戏路径之前；路径之后的参数全部原样传给内核。
- krkr 的 `Res/`（DroidSansFallback.ttf、default.cur）必须与 `vnrun` 可执行文件同目录：`make` 会自动复制到
  `build/bin/Res`，`make install` 安装到 `/usr/local/bin/Res`。
