# 能力范围与已知限制

本文描述引擎的模块能力和兼容边界。具体样本的测试结果见[验证记录](verification.md)；
E-mote 的逐项证据、未知项和排期以[能力证据](emote-capability-evidence.md)与
[验收账本](emote-plan.md)为准。

构建、链接、导出检查或合成测试通过，不代表真实游戏、设备或官方运行时行为一致。

## 模块能力

| 模块 | 能力 |
| --- | --- |
| **包层** | pf8 读取器与自动派生密钥（`SHA1(file[7:7+index_size])`，20B 周期 XOR）；多包补丁链（`.000/.001/…`）覆盖；链条未命中时回退读取包旁散装文件，拒绝绝对路径与 `..` |
| **配置** | `system.ini` 的 WINDOWS／ANDROID／IOS／WASM／SWITCH／PS4 节 |
| **脚本** | Lua 5.1.5 与 `e` 桥表；`system/init.lua` 启动链、adv 框架；iet 解释器；可重入原生 asb runner；`$` 表达式求值；无 `system.ini CHARSET` 的 CP932/Shift_JIS `.iet`/`.lua` 源码按原始字节运行（不转码，保持 Lua 字符串字面量语义；`.iet` 括号扫描按 CP932 双字节跳过，避免尾字节 `[ ] \` 误拆标签）；`[exit]` 及宿主窗口关闭前调用游戏的 `system_save()` 并写回 `system.dat`（退出确认的“下次不再确认”等设置持久化）；`calllua` 的 `function` 属性支持 `$` 变量；框架 `tags.<name>`/Lua 全局标签优先于同名宏标签（避免 `[autosave allow="1"]` 误触发 `*autosave` 覆盖自动存档）；按键 override、逐帧边沿派发、事件过滤器与 auto-read |
| **文本** | 消息层 `chgmsg`／`print`／`rt`／`sceout`／`scein`（隐藏/恢复已渲染页而不清空；读档检查点恢复当前消息层与嵌套栈）；`print`/ruby 文本入页时把 CP932 字节归一化为 UTF-8；stb_truetype 多行栅格化与 `.rft`（rft3）光栅字体原生渲染（按 Shift_JIS 码位布局读取每字号 PNG 字模，缺失的请求字号缩放最近字库；多字体共存：字形图集按字体 ID 区分单元，切换对话/通知字面不会使其它层文字错字）；按层 font rect 与 wrap 折行；`layered=1` 的消息层在未注册任何 font 样式/默认值时不着屏（如 SLEEPLESS 存档槽无样式的摘要层，避免所有槽文本挤在舞台原点）；对齐、描边、ruby、基本禁则／悬挂、逐字入场、点击补全与按层多页 |
| **图层** | lyc／lyprop／lydel／lyevent；按图层 ID 排序（同主层内逐段比较，十进制段按数值：`1.0.-1` < `1.0.0` < `1.0.7.bg` < `1.0.12`/`1.0.18.fg`，非数字段按文本且排在数字段之后，避免立绘/CG 被更小字面值的背景盖住）；父子变换与逆矩阵命中测试；draggable／dragarea；lytween／tween（带 `delay` 时先保持 `from` 起始值再动画；零时长 `wait` 只等文字显现/转场，不被背景 30s 平移 tween 阻塞）、trans（以最近宿主帧为旧帧源，脚本中途 `[flip]` 不污染转场）和 lyshader；中间层蒙版／裁剪 |
| **渲染** | GLES2 层合成器、stage 坐标与 SIDECUT letterbox 视口；场景 FBO；`takess`／`savess` PNG 快照；draw[] 层诊断日志 |
| **音频** | stb_vorbis 分块流与平台音频后端（OpenSL ES／OHAudio／AudioUnit／ALSA）；BGM／SE／语音；曲目接续、逻辑声道、定时增益／声像与交叉淡化；`[wait se=]`、`setonsoundfinish` 和生命周期静音 |
| **视频** | 可选 FFmpeg 解复用／解码；支持全屏或指定图层、循环、等待与取消键 |
| **存档** | Pluto 值图编解码；BOWS／1003 变量／图层日志与 BOWG 全局银行导入；自有 ARCV 检查点（原子写入与校验）和场景 PNG 缩略图；存档场景中失效的绝对缩略图路径读档时按文件名重定位到当前存档目录（移动游戏目录后旧档仍可读取） |
| **E-mote** | 部分 PSB v2–v4、MDF／zlib 与有限 lzfs；多种纹理格式、有限场景求值、GLES 绘制和 `EmotePlayer`／Lua 代理。并非完整 SDK，详见专项能力文档 |
| **输入** | 归一化键事件、触摸／tap、slider 拖拽和事件过滤器 |
| **JNI** | 原有 JNI 接口、`ANativeActivity` 与 DebugBridge.nativeInstall 引导 |
| **日志** | `OutputLog(level,msg)` 到 `Artemis` tag／stderr；宿主 `SetLogSink` 次级输出钩子；tag[trace] 移植诊断 |

## 非目标与已知限制

### E-mote

- 不保证完整 SDK 等价，包括任意模板实例化、所有 stencil 模式、复杂继承／深度／混合、独立阴影／光照、粒子与物理。
- 多文件 PSB、ETC1／PVRTC、部分帧曲线与部分控制元数据仍未完整支持；部分输入会降级加载并记录 `UnsupportedFeatures`。
- 自有 ARCV／`onLoad` 恢复不保证表情、timeline 和 blend 状态与官方运行时精确一致。
- `contains`／`hitTest` 等部分 Lua 接口属于项目扩展，不能据此推断官方样本也提供相同接口。
- 加载成功、合成回归或有限真实游戏观察不能替代同变量、同帧的官方对照。

具体支持项和未实现项以[E-mote 能力证据](emote-capability-evidence.md)为准，避免在多个文档中重复维护易过时的数量和性能记录。

### 存档与运行时

- 不支持原版任意 VM 状态快照、BOWS／BOWG 双向写出或内嵌截图导入；自有 ARCV 检查点不是 BOWS 等价物。
- 真正 EGL context loss 后的无损 GL 重建尚未实现，进程被系统终止也不会自动恢复会话。
- HLSL 仅覆盖已验证游戏使用的运行时子集，不是通用 D3D HLSL 编译器。

### 文本与资源

- 混合字体／嵌套样式、竖排、复杂 ruby 分配和完整字形塑形仍未完整支持。
- `.rft` 光栅字体按 `rft3` 容器原生解析（第 1 个单位起为 PNG 字模，ASCII/Latin-1/Shift_JIS 槽位映射），不支持的字符以 `?` 字模替换；未提供具体字号的只有在缩放最近字库后渲染。
- `.050+.051…` 巨大数据卷使用的旧代 pf6 读取器尚未实现；pf2／明文 PF6 布局已支持。
- 密钥派生是独立课题，个别标题的自定义魔数／密钥不属于自动派生范围。

### 宿主与验证

- Android 官方壳和 Tyranor-Next 的 Activity／插件合同需要分别验证；动态导出存在不代表 JNI 行为兼容。
- 各平台的真实设备覆盖、完整剧情矩阵和官方运行时同状态对照仍是持续工作，不能由单一样本或另一平台的结果代证。
- 宿主特定的生命周期、窗口恢复和平台纹理集成要求见[嵌入指南](embedding.md)。
