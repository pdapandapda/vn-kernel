# artemis-compat

**自研 Artemis Engine 兼容运行时，支持 Android、HarmonyOS 与桌面宿主，提供可独立构建的 `libartemis.so` 和可嵌入的 `artemis::core`。**

项目使用 C++17 与 CMake，覆盖资源包、脚本、图层、渲染、音频和存档等运行时能力，
目前已应用于 [Tyranor-Next](https://github.com/SIRENA-Core/Tyranor-Next) 与
[NextScene](https://github.com/howtomakeaname/NextScene)，也可接入其他宿主和游戏运行环境。

[快速开始](#快速开始) ｜ [构建与接入](#构建与嵌入) ｜ [架构](#架构) ｜ [核心能力](#核心能力) ｜ [验证](#验证与兼容状态) ｜ [文档](#文档)

> **欢迎 Star 与共建**：无论是一次新游戏验证、一份兼容性报告，还是通用修复、新宿主接入和测试用例，
> 都能帮助项目继续前进。已实测游戏清单只是验证记录，不是支持白名单。

artemis-compat 按文件格式、接口、标签语义和输入／输出行为定义兼容范围；不复制或改写未经许可的
第三方实现，不含闭源中间件，不分发游戏资产、官方二进制或按标题的密钥。

## 接入方式

| 方式 | 本仓库提供 | 适用场景 |
| --- | --- | --- |
| Android 共享库 | 保留 JNI／`ANativeActivity` 接口的 `libartemis.so` | Tyranor-Next、原始 Android 模板壳及其他 Android 宿主 |
| CMake 嵌入 | `artemis::core`、可选择的图形与音频后端 | NextScene、HarmonyOS 宿主及其他自有运行时 |
| 桌面开发工具 | `artc`；macOS 提供 `artemis-mac`，Linux 提供 `artemis-linux` | 封包检查、脚本驱动、合成回归和真实 GL 调试 |

引擎不依赖 Flutter 或特定下游产品。下游负责窗口、帧循环、平台呈现和应用交互，
本仓库负责可复用的引擎语义与平台后端。

## 快速开始

要求 CMake ≥ 3.16、C++17 编译器和 zlib。FFmpeg 为可选依赖；未找到时视频解码编译为桩。

```bash
git clone https://github.com/SIRENA-Core/artemis-compat.git
cd artemis-compat

cmake -S . -B build-test -DCMAKE_BUILD_TYPE=Release -DARTC_BUILD_TESTS=ON
cmake --build build-test -j8
ctest --test-dir build-test --output-on-failure
```

回归测试使用合成夹具，不需要也不会下载商业游戏资源。

## 构建与嵌入

### Android 共享库

准备 Android NDK，然后构建 `arm64-v8a` 共享库：

```bash
ANDROID_NDK=$HOME/Library/Android/sdk/ndk/<version>
cmake -S . -B build-android \
  -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-21 \
  -DARTC_BUILD_JNI=ON \
  -DARTC_BUILD_CLI=OFF
cmake --build build-android -j8
# 产物：build-android/libartemis.so
```

发布前还应运行 `tools/check_android_exports.py`，并通过实际 Android 宿主验证 JNI、
NativeActivity、音频和生命周期行为。完整命令见[嵌入指南](docs/embedding.md)。

### CMake 嵌入

```cmake
add_subdirectory(third_party/artemis-compat)
target_link_libraries(my_runtime PRIVATE artemis::core)
```

作为子工程接入时，CLI、Android JNI 和 Cocoa 宿主默认关闭。宿主拥有窗口、GL context、
帧循环、输入与 UI；`EngineContext` 拥有资源包、配置、音频、脚本和渲染对象图。

NextScene 在 HarmonyOS 上通过该接口将核心链接进 `libengine_api.so`，其 OHOS 构建与
联合开发配置见[嵌入指南](docs/embedding.md)。其他宿主也可使用同一接入方式，不需要引入下游产品依赖。

## 架构

```text
                         artemis::core
          资源包 / 配置 / Lua / iet / asb / 图层 / 渲染 / 音频 / 存档
                    │                         │
          Android JNI + NativeActivity        │ CMake 嵌入
                    │                         │
             libartemis.so               宿主原生库
                    │                         │
              Android 宿主              HarmonyOS / 其他宿主

独立开发工具：artc（CLI）、artemis-mac（Cocoa + OpenGL）与 artemis-linux（GLFW + EGL/GLES2）
```

同一核心服务不同宿主，同时保持 Android 既有 JNI 签名和 NativeActivity 入口不变。

## 核心能力

| 子系统 | 当前实现 |
| --- | --- |
| 资源与配置 | pf8、多包补丁链、散装文件回退；`system.ini` 多平台配置 |
| 脚本与输入 | Lua 5.1、iet／asb、表达式、事件过滤、键盘与触摸输入 |
| 文本与图层 | 多行文本、ruby、描边、逐字显示、图层树、命中测试、拖拽、补间与过渡 |
| 渲染 | GLES2 合成、移动端 GLSL、中间层蒙版／裁剪、PNG 快照；macOS 桌面 GL 适配；Linux 原生 EGL/GLES2 |
| 音频与视频 | Vorbis 流式播放、BGM／SE／语音、声道控制与淡化；OpenSL ES、OHAudio、AudioUnit、ALSA；FFmpeg 可选 |
| 存档 | Pluto 值图、BOWS／BOWG 导入、自有 ARCV 检查点与场景缩略图 |
| E-mote | 部分 PSB／MDF、纹理解码、场景求值与播放能力；**不是完整 SDK 等价实现** |

详细实现范围和未实现项见[能力范围与已知限制](docs/compatibility.md)，E-mote 的逐项
证据见[能力说明](docs/emote-capability-evidence.md)。

## 渲染管线

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/rendering-pipeline-dark.svg">
  <img alt="artemis-compat 渲染架构：虚线表示宿主帧调用时序，实线表示图层、纹理与 FBO 数据流；Stage Mask 在 RunEnterFrame 阶段生成，Scene FBO 分别连接旧帧捕获、快照读回和宿主呈现" src="docs/assets/rendering-pipeline.svg">
</picture>

宿主依次执行输入分发、`LuaEngine::RunEnterFrame`、ASB／队列标签、`Compositor::Update`、
重绘门控与 `Compositor::Draw`。E-mote 在帧更新阶段提前生成 Stage Mask；正式绘制时，
`draw_range` 递归处理图层和效果组，`LayerShaders` 将中间表面合成回父目标。

Scene FBO 保留当前场景：`BeginTransition` 将其捕获为 `last_frame_tex_`，过渡 overlay 再绘回
Scene FBO；`Snapshot` 读回 RGBA，由调用方编码 PNG；最终恢复宿主 GL target，全屏绘制
`scene_tex` 并执行 Present。

## 开发工具

### macOS 原生宿主

```bash
cmake -S . -B build-mac -DCMAKE_BUILD_TYPE=Release
cmake --build build-mac --target artemis-mac -j8
./build-mac/artemis-mac "/path/to/game"  # 目录或 root.pfs；默认 --os windows
```

宿主支持脚本化触摸和快照，可用于不依赖移动设备的渲染与存档调试。

### Linux 原生宿主

需要 pkg-config 及 GLFW 3、EGL、GLESv2（如 Mesa）开发包；ALSA 开发包可选，
命中时宿主使用 ALSA 播放音频，否则退回静音桩。

```bash
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --target artemis-linux -j8
./build-linux/artemis-linux "/path/to/game"  # 目录或 root.pfs；默认 --os windows
```

`artemis-linux` 使用 GLFW + EGL/GLES2 窗口，支持与 macOS 宿主相同的
`--save-dir`、`--frames`/`--exit-at-frame`、`--tap x,y@frame` 和
`--snapshot out.png@frame` 调试选项。`ARTC_GLFW_PLATFORM=x11|wayland` 可指定
GLFW 后端（默认自动，失败时回退 X11），`ARTC_ALSA_DEVICE` 可指定 ALSA 设备
（默认 `default`）。核心库仍可用 `ARTC_GRAPHICS_BACKEND=GLES` 和
`ARTC_AUDIO_BACKEND=ALSA` 单独构建。

### artc CLI

```bash
artc list    <pack> [--key <hex>]           # 列出包内文件
artc verify  <pack>                         # 抽验首文件解密魔数
artc ini     <pack> system.ini              # 打印包内 ini
artc extract <pack> <name> [-o out]         # 抽取单个文件
artc runlua  <pack> system/init.lua         # 试运行启动脚本
artc runiet  <pack> <script>                # 运行 iet 剧本
artc asb     <pack> <name>                  # 解码编译脚本
artc drive   <pack> --frames N --tap x,y@f  # 帧循环驱动与触摸注入
```

## 验证与兼容状态

项目仍处于持续完善阶段，兼容性取决于游戏版本、资源形式和宿主环境。验证结论按以下层级分别记录：

1. **合成回归**：证明明确的行为不变量，不代替真实游戏测试。
2. **构建与导出检查**：证明编译、最终链接和必要符号存在，不代替 JNI 或设备行为验证。
3. **真实游戏与设备**：记录具体宿主、版本和操作路径，不以标题页或局部流程代表完整游戏验收。
4. **官方行为对照**：只有状态与条件一致时才作等价结论，不以静态分析代替运行验证。

样本结果见[验证记录](docs/verification.md)。Android、HarmonyOS、iOS 与桌面宿主的结果分别报告，
不以一个平台的成功推断另一个平台通过。新游戏的实际兼容性取决于其脚本标签、资源格式、
E-mote 能力和宿主环境，欢迎按具体标题与版本验证并反馈。

## 参与共建

欢迎提交 Issue、Pull Request、兼容性报告和测试用例。可以参与的方向包括：

- 修复通用引擎行为，并补充可复现的回归测试。
- 接入新的宿主或平台后端，保持现有接口和默认行为稳定。
- 验证新游戏，记录版本、宿主、操作路径和实际结果。
- 完善文档、开发工具和问题复现方式。

修改前请阅读[开发规范](AGENT.md)。通用修复先在上游完成，再由下游固定发布后的提交；
不要把针对单一游戏或单一宿主的临时绕过直接下沉为通用行为。

## 文档

- [嵌入指南](docs/embedding.md)：CMake、Android／OHOS 宿主合同、后端选择与检查命令。
- [能力范围与已知限制](docs/compatibility.md)：模块能力、非目标和兼容边界。
- [验证记录](docs/verification.md)：样本实测结果与验证口径。
- [E-mote 能力证据](docs/emote-capability-evidence.md)：支持项、未知项和证据等级。
- [开发规范](AGENT.md)：模块分层、行为保持、测试和提交要求。

## 许可

- 本仓库源代码、构建文件和文档采用 **GNU GPL v3**，见 [LICENSE](LICENSE)。
- `third_party/lua-5.1.5` 采用 MIT 许可证。
- `third_party/stb_vorbis/stb_vorbis.c` 采用 public domain／MIT，见文件头。

部分引擎行为修补与新增模块来源于 [NextScene](https://github.com/reAAAq/KrKr2-Next)
对 artemis-compat 的 vendor 修补。第三方组件按其自身许可证分发，详见
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
