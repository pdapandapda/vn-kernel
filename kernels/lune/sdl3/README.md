# lune SDL3 前端开发记录

C 语言实现，引擎解释器在 `engine.c`，SDL3 + SDL3_ttf 界面在 `main.c`。

> 本文按版本时间顺序记录实现过程与验证日志，**最新状态以文末 v3.41 及根目录 [README.md](../README.md) 为准**。

## 当前状态（v3.41）

- 旧作《冥刻学園受胎偏》与 2018 新作《ようこそスケベエルフの森へ》《巨乳エルフ母娘催眠》主流程、EXTRA、存读档均已验证。
- 三作脚本并集 **91** 个 opcode 全部完整实现，完整功能表见根目录 `README.md`。
- 官方 42,631 字节槽位存档、24-bit BMP 缩略图与 2,063,470 字节系统档 `savedata.000` 双向互通；全屏/分辨率同步写入 `savedata.000` 的 `0x100..0x102`。
- 余下章节为历史版本记录，早期“尚未实现”仅代表当时进度。

## 编译

```bash
cd sdl3
make               # 生成 lune 与 lune-debug
sudo make install  # 安装到 /usr/local/bin
```

依赖：SDL3（`pkg-config sdl3`）、SDL3_ttf、libvorbisfile、gcc、iconv（glibc 自带）、Noto Sans CJK 字体。

## 运行

```bash
P=/path/to/game/srp.pac
./lune "$P"                 # 默认入口
./lune "$P" N0_0030_011     # 指定脚本入口
./lune "$P" 00_01           # 2018 新作入口
```

## 操作

- `SPACE` / `ENTER` / 鼠标左键：推进对白；逐字显示中点击跳过
- 方向键 / 鼠标悬停 + 点击 / 回车：选择选项与菜单项
- `A` 键：切换自动播放
- `L` 键：打开 Backlog
- `ESC` / 鼠标右键：关闭界面或返回

## 常用环境变量

| 变量 | 作用 |
|---|---|
| `SIM_AUTO=1` | 启动即为自动模式 |
| `SIM_SHOT=/tmp/out.bmp` | 延时保存一帧并退出 |
| `SIM_SHOT_DELAY=10000` | 截图延迟（毫秒） |
| `SIM_TRACE=1` | stderr 输出 VM / 音频 / 图形追踪 |
| `SIM_DEBUG=1` | 启用调试日志 |
| `SIM_SAVE_DIR=dir` | 指定存档目录 |

完整测试钩子（`SIM_SKIP`、`SIM_CHOICES`、`SIM_LOAD_SLOT`、`SIM_SYS_CLICK` 等）见各版本记录。

## 资产驱动 UI (v0.2)

- 新增 grpimg.c / ui_assets.c：解码 Agrd.pac 中的 GRP 图像为 RGBA 纹理（RLE 规则见 REPORT.md 第八节）。
- 对白底图使用 sys_window_base（由资产像素与 alpha 绘制，调制为深色）。
- 选择支由脚本 G10/0x2b 指令指定的 2_Select_base / 2_Select_button 驱动，按资产头 y0=211 放置。
- 已移除所有手写的 fill_rect/stroke_rect 选项框与文本框，仅保留字体文字与选中项变色。

## 背景与立绘 (v0.3)

- 已按 G20/OP=0x0000 切换背景（Bgrd.pac），G20/OP=0x00cb 显示角色立绘（Bgrd.pac / grd_2.pac）。
- 立绘使用素体资产（如 C07a_01_0_0_0_00），表情叠加层尚未合成。
- SIM_AUTO_MS=30 可加速自动播放用于调试。

## 表情叠加层 (v0.4)

- 解析 `_charafilemacro` 得到 fm_ 名对应图层表；各层按共享画布坐标 (x0, canvas_h-y1) 叠加后整体缩放落屏。
- 对齐方案与坐标示例见 REPORT.md 第十节。

## 录像校准布局 (v0.5)

- 依据 Lutris 实机录像校准立绘缩放/位置、对白窗口、装饰线、底部按钮栏与点击提示动画。
- 角色名/对白位置与字号、台词「」括号、阴影均已按录像对齐；SIM_HUD=1 可看调试信息。

## 配置驱动布局 (v0.6)

- 新增 cfg.c/cfg.h 解析 srp.pac 尾部 `[GAMESYSTEM]`/`[MESSAGEWINDOW]`/`[SELECT]` 等配置段。
- 对白窗口、文字、角色名、点击动画、底栏按钮（遍历 TWB_* 条目）和选项列表坐标/字号均改由配置读取，无硬编码坐标表。

## 音频 (v1.0)

- 新增 `audio.c/audio.h`：导入 `mus.pac`（自定义 'D' 头 + s16le PCM 44.1k 立体声，支持循环起点）、
  `se.pac`/`sse.pac`/`vic.pac`/`vic_2.pac`（Ogg Vorbis，libvorbisfile 解码）。
- 引擎 G30 声音指令通过 `vm_set_sound_cb` 回调驱动播放：BGM/SE/语音/停止/音量；
  对白事件 `voice` 自动播放对应语音。
- 混音输出经 SDL3 音频流（44.1kHz s16 立体声），`audio_pump()` 每帧补队列。
- 调试：`SIM_TRACE=1` 打印 [audio]；`SIM_AUDIO_DUMP=/tmp/mix.pcm` 转储混音；`SIM_AUDIO_STAT=1` 退出统计。

## 配置驱动的 QSAVE/QLOAD/SKIP (v1.1)

- `[MESSAGEWINDOW] TWB_*`（group=2）自动成为可点击底栏按钮，动作按后缀 `QSAVE/QLOAD/SKIP/AUTO/SYSTEM/VOICE` 分派。
- QSAVE/QLOAD 使用引擎约定槽位 999：`<game>/save/savedata.999` + `savedata999.bmp`（首次覆盖外来存档备份 `.orig`）；
  快照由 `vm_serialize/vm_deserialize` 保存脚本 ip/调用栈/背景/立绘/事件/BGM 位置，读档恢复音频并清背景缓存。
- SKIP 快速推进 EV_TEXT，遇到选择支/菜单/END 停止，支持 `[SYSTEM] SYS_DEF_V_SKIP` 语音停止设置；AUTO 延时取 `SYS_DEF_AUTOSPEED`。
- 调试变量：`SIM_TRACE`、`SIM_SAVE_DIR`、`SIM_QSAVE_AT`、`SIM_QLOAD_AT`、`SIM_SKIP_AT`、`SIM_HUD`。

## OP / ED 演出播放 (v1.2)

- 支持 `G50/0x28`/`0x29` 定时等待（`EV_WAIT`，可点击或 SKIP 跳过，`SIM_NOWAIT=1` 关闭）。
- `G20/0x0000` 支持 `bl`/`wh` 纯色层与按 mode 的交叉淡入/淡出；`G20/0x0008` 支持特效图像层（高图垂直平移、普通图淡入）。
- 开场：attention → logo → brand_call → title1 动画 → title2 菜单；结局：staffroll 的 staff00..staff15 + BGM20 幻灯片与淡出。
- 本作无 `mov.pac` 影片资源；若后续提供影片包，需要另接视频解码输出到背景层。


## 变量 / Backlog / SYSTEM菜单 / CG帧切换 (v1.3)

- 脚本变量 7 组 bank（`$tmp/$glo/$map/$sta/$sys/$hsc/$cgv`），由 exe 反汇编确认语义：
  `G50/0x01` 算术赋值、`G50/0x02` 条件赋值、`G10/0x04` 条件跳转（== != > < >= <=）、
  `G50/0x00` 清变量、`G50/0x03` 初始化 CG/H 标记；快照 v3 保存全部变量。
- `G20/0x0002` 即时切换背景/CG 帧。
- `G40/0x0000` 退出游戏、`G40/0x0017` 打开主页 URL、`G40/0x0014/0x0015` 打开存读档界面（回调已接）。
- Backlog：`L` 或底栏 log 打开，内容来自对白历史；按 `[BACKLOG]` 配置分页显示，滚轮/↑↓翻页，ESC/右键关闭；
  `clear`(TWB_CLOSE) 可隐藏/恢复对白框。
- SYSTEM 菜单：所有按钮/页签/滑块按 `SYSTEM_PARTS_*` 坐标可点击；设置项默认取 `SYS_DEF_*`，
  改动持久化到 `<save_dir>/system.cfg`。调试：`SIM_SYS`、`SIM_SYS_CLICK`、`SIM_SYS_CLICK_AT`、`SIM_BACKLOG_AT`。


## 存档槽界面与 FILEMACRO 分层CG (v1.4)

- 解析 `_filemacro`（`fm_*` → Cgrd/Dgrd/grd_2 分层资源），背景/事件CG `G20/0x0000/0x0002` 支持多层按画布坐标叠加。
- 存档格式 v4 增加时间戳与对白摘要；`savedata%03d.bmp` 为缩略图。
- `G40/0x0015` 打开 LOAD、`G40/0x0014` 打开 SAVE；界面完全读 `[SAVE]`/`[LOAD]` 布局：
  10页×10槽（000..099）+ オートセーブ(998) + データ削除 + return；显示缩略图/摘要/时间。
- 键鼠：点击槽位读/存，方向键+Enter，PageUp/PageDown/滚轮翻页，Delete 删除，ESC/右键关闭。
- 调试：`SIM_SL_OPEN=1|2`、`SIM_SL_OPEN_AT`、`SIM_SL_CLICK=x,y`、`SIM_SL_CLICK_AT`。

## 调试版（后台日志）与 G20/0x006e 动画层 (v1.5)

- `make` 同时生成 `lune` 与 `lune-debug`；两版功能/画面完全一致。
  debug 版默认向 stderr 输出后台日志（无前台 overlay）：
  `[vm ]` 脚本指令追踪、`[in ]` 输入信号、`[clk]` 点击坐标、`[ev ]` 事件。
  `SIM_DEBUG=1/0` 开关日志（release 也可开启）、`SIM_DEBUG_LOG=path` 写日志文件。
- `SIM_INPUT="move:x,y@ms;click:x,y@ms;key:SPACE@ms;wheel:0,-1@ms;...@ms"` 通过 SDL_PushEvent 注入输入。
- `G20/0x006e`：13×i16 + 资源名，创建/更新命名动画层（位置/缩放随时间补间），支持 `fm_*` 角色立绘与
  Agrd UI 资源（Item/Status 界面）；`G20/0x0000` 清空全部、`G20/0x00cb` 清空 `fm_*`、`G20/0x00c8` 清空静态立绘列表；
  动画层随存档尾部保存（旧 v4 存档兼容）。

## 立绘布局与清除修正 (v1.6)

- G20/0x00cb：水平槽位来自引擎表（单角色 640；双角色 340/940；三角色 640/340/940），
  脚本 `name/vy/sx/sy` 的 `vy` 为垂直偏移，画布中心 y = vy + ch/2；支持 `-` 空槽占位。
- G20/0x0000 切换背景时清空静态立绘列表（0x00c8 同样仅清静态列表），0x0002 保留；
  0x6e 动画层不随 0x00c8/0x00cb 清除；0x6e `fm_*` 改用同一画布中心公式。

## 窗口样式 / 悬停菜单与底栏升起 / 存档界面渐变 (v2.0)

- G00/0x50 切换消息窗口图形样式 1/2（`sys_window_base/button/menu_a/menu_b/click_wait` 后缀 01/02），
  随快照保存；`SIM_WIN_STYLE=1|2` 可强制测试。
- `[MESSAGEWINDOW]` TWB group1 = 右侧竖排菜单（126x720 画布，x=1154；系统 SAVE/LOAD/SYSTEM/TITLE/END）；
  group2 = 底部工具栏（1280x78，y=642，花纹 + 按钮）。鼠标悬停触发（exe 0x422b70）：
  侧栏进入即显示、离开 200ms 淡出；底栏进入时整体 200ms 从下方滑上来（含 MENU 徽标），离开即隐藏；
  悬停项使用按钮图集第二行高亮。
- 存档槽界面打开 350ms 淡入、关闭 500ms 淡出，离屏渲染目标整体 alpha 合成；缩略图在界面绘制前抓取。

## 脚本菜单（Map 选择/Item 菜单）与 3 态按钮高亮 (v2.1)

- 反汇编确认 G10 操作码：`0x28` 重置 `$map[100]=1`（菜单项可见性/可用表），`0x29 MENU_ON`
  定义 base/button 资源，`0x2b MENU_DEF` 定义菜单类型/数量/base/sheet，`0x32` 标题点击矩形，
  `0x33` 文本按钮项（8×u16 + 目标标签），`0x34` 图像按钮项（目标 x,y / 源 x,y,w,h + 悬停/点击 SE + 目标标签）与 `$gloNNN` 数值文本。
- 菜单定义块结束后 VM 在首条非定义指令前暂停并返回 `EV_MENU`；点击/回车选中后在当前脚本内跳转到
  该项给出的标签（`<script>,<label>` 调用同时支持逗号后的 label）。
- `G10/0x28` 的 `$map[i]=0` 控制对应项隐藏；`G50/0xcb/0xcd` 开关 UseItem/status 小部件；
  MAP 选择画面的 `BG0100_b/c/g` + `map_button` 缩略图按 `0x34` 的 src/dst 矩形直接绘制
  （与实机录像/截图逐像素一致），`se_0003/se_0004` 播放悬停/点击音效。
- 通用 3 态资源规则：交互资源纵向排列 normal / hover / pressed 三份（源 y += 0, h, 2h）。
  选项框 `sys_select`（928×67×3）位置按 `[SELECT]`：整块以 `SELECT_POSY` 垂直居中，
  步进 `SELECT_HEIGHT+SELECT_NEXT_Y`，行状态 0/1/2；选择改为鼠标按下显示 pressed、抬起在同项上触发。
- 标题菜单：`MENU_ON` 的 button 资源（`title3_on`）按 `0x32` 点击矩形裁剪覆盖实现悬停高亮。
- 工具栏 `TWB_*`、右侧竖菜单、SYSTEM 设置按钮（`SYSTEM_PARTS_*` 源 y + h/2h）、
  存读档槽界面（槽框/页码/自动/删除/返回）均按同一 3 态规则绘制悬停/按下态。
- `SIM_INPUT` 注入容量提升到 160 事件（原 32 截断）。

## 内存管理 / 缓存回收 (v2.2)

- 纹理缓存 `ui_assets.c`：最多 256 项，按 `w*h*4` 计量的字节预算（默认 96MB，可用 `SIM_TEX_MB` 调整）
  LRU 回收；每帧 `ui_tex_frame_tick()` 标记本帧引用过的纹理（背景/转场前背景/UI 面板）不会被当帧回收；
  缓存满不再直接返回 NULL，而是淘汰最久未用项后复用槽位（修复 256 项后资源加载失败的问题）；
  淘汰/加载后 `malloc_trim(0)` 把解码缓冲还给系统。
- 文本纹理缓存：`draw_text*` 不再每帧 `TTF_RenderText_Blended`+建/删纹理，改为按
  (字体, 颜色, 字符串) 缓存渲染结果（512 桶哈希 + LRU，上限 768 项 / 16MB）。
- 换行布局缓存：`draw_wrapped` 缓存按 (文本, 最大宽度) 切好的行，避免每帧对每个字符前缀重复
  `TTF_GetStringSize`（原为 O(n^2) 排版开销）；上限 32 组。
- 音效/语音 PCM 缓存：`audio.c` 解码后的 s16 PCM 按名字缓存（96 项 / 32MB，LRU；
  正在播放的通道持有引用不会被淘汰），不再每次播放都重新解码 Ogg 并 malloc/free。
- 修复 `grpimg.c` `ui_load` 的真实泄漏：4 个通道平面缓冲 `chs[4]` 解码后未释放（valgrind 报 definitely lost），
  现已在生成 RGBA 后释放；valgrind 确认 0 definite / 0 indirect lost。
- 退出时释放文本、换行、纹理缓存；`SIM_TRACE` 会打印 `[tex] evict ...`。

## 立绘槽位清除 / 音效延迟修正 (v2.3)

- **G20/0x006e 改为槽位覆盖语义**：exe 0x429aad 把载荷字段 `P[1]` 当作图层槽位（0..9，对应 exe 10 槽图层表 id 5..14），
  每次 0x6e 直接覆盖该槽位而不是按名字追加；此前按资源名累积保存导致同一场景旧动画层永不消失、立绘不断叠加。
  读档时按原 `nparts`（P[1]）重新落位，旧存档兼容。
- **清除时机**：反汇编确认 `G20/0x00c8`（0x429d59）与 `G20/0x00cb`（0x42a099）入口都调用 `0x41a990` 清空 10 个图层槽
  （含 0x6e 槽位）；模拟器现在在这两个操作码执行时调用 `anim_clear()`，修复 N0_0100_014 中 [230] 的シスター残影
  与 [245] 新立绘叠加成两个立绘的问题（[250] 截图现与 Lutris 实机一致：仅单个立绘居中）。
- **音频队列延迟**：`audio_pump` 的预混队列从 0.5s 缩短为 45ms（块 256 帧），消除点击/SE/语音被提前混好的
  0.5s 旧 BGM 堵在后面造成的音画不同步（此前地图缩略图点击音 `se_0004` 要等到进入下一场景才听到）。
- `SIM_INPUT` 注入上限提升到 512 事件、缓冲 16KB，便于长脚本回放验证。

## 脚本选项菜单 (G10/0x33 文本按钮) 渲染与 MENU_DEF 字段修正 (v2.4)

- 修复 G10/0x33 `cmd=0x10` 选项项完全不绘制导致“到了选择支点击没反应”（EV_MENU 已出现但屏幕无按钮）的问题：
  - 按 `MENU_DEF` 的 base 资源（如 `2_Select_base`）绘制菜单底板（仅当菜单含文本按钮且 base 非 `0000`/非当前背景时）；
  - 按 `MENU_DEF` 的 button 图集（如 `2_Select_button`）以载荷 8×u16 的
    `dst(x,y), src(sx,sy), w,h, ...` 裁剪绘制选项按钮；
  - 源坐标是图集**画布坐标**，裁剪时需减去资产的 `place_x/place_top` 偏移（`2_Select_button` 为 9px），
    由此三态 `src_y + state*h` 正好对齐 normal / hover / pressed 三个图像（如 受け入れる 悬停出现六芒星）；
  - 悬停/按下态沿用通用 3 态规则，与命中矩形一致。
- 修正 `G10/0x2b MENU_DEF` 字段解析：载荷为 `bg,base,button` 三个逗号字段（首字段可空），
  原实现只取前两个导致 `capdata200,Item_frame,Item_ico` 之类菜单取错 base/button；
  现在 base 取第 2 字段、button 取第 3 字段。
- 验证：`N1_0030_012` 选择支现在显示 2_Select_base 装饰板 + 「抵抗する」/「受け入れる」按钮，
  悬停/点击命中正常（点击 受け入れる 执行 `ser_003` 并回到选择支循环，点击 抵抗する 进入 `90_MAP00`）；
  `90_MAP01_01` 地图菜单与修改前逐像素一致。

## G20/0x0001 闪回 CG 背景与选项界面工具栏 (v2.5)

- **G20/0x0001（GFX01）**：exe 0x4283f0 读取 `[u16 mode][u8 style][name]`（名偏移 +3），清空角色/图层后设置背景；
  style=1 为怀旧/闪回滤镜。原实现未处理该操作码，N0_0040_011/012/013 等报完话题后背景停留在上一幕的 `bl` 黑屏。
  现已按 0x0001 设 `fm_xxx` 背景（经 `_filemacro` 分层绘制），并在 `g_bg_mode` bit8 记录滤镜标记（随快照保存），
  `ui_tex_get(..., tint=2)` 按与原版 Lutris 截图拟合的公式做暖褐单色化：
  `gray=(r+g+b)/3; R=0.955g+43.3; G=0.9785g+31.1; B=g`（clamp）。
- **选项时底部工具栏/侧边菜单**：`ui_groups_update` 的 active 条件原先仅 `EV_TEXT`，选择支/脚本菜单（EV_CHOICE/EV_MENU）
  时底栏与侧栏无法呼出；现把 EV_CHOICE、EV_MENU 纳入 active，并抽出 `draw_bottom_toolbar()` 在选项/菜单画面同样绘制，
  鼠标下移到底部条或右边缘仍可呼出并点击（Q.save/Q.load/log/system 等）。
- 验证：N0_0040_012[4] 后背景显示 fm_005_0003 的暖褐单色 CG（与用户 Lutris 截图一致），不再黑屏；
  N1_0030_012 选择支上悬停底部/右侧可滑出工具栏与竖排菜单（截图确认），地图选择画面回归像素一致。

## 读档后无法点击继续修复 (v2.6)

- **根因**：
  1. 标题界面选择 LOAD 时，`start` 脚本 MENU 分支在 `G40/0x0015` 打开读档界面后继续执行 `GOTO TITLE2`，
     重新进入标题菜单定义；`G10/0x32` 的 `parse_title_item` 发现标签已存在于 `g_ti` 就直接 `return`，
     没有向当前菜单 `g_mitems` 添加项（`MENU_ON` 已 `menu_begin()` 清空），于是出现 `EV_MENU nopts=0` 且
     `g_menu_pending=1` 残留。
  2. `vm_deserialize` 只恢复脚本/变量/角色/选项标签，未重置脚本菜单状态。读档后 `g_menu_pending` 仍为 1，
     下一次 `vm_next` 立刻停在菜单等待分支返回空 `EV_MENU`（0 项），点击命中不到任何项，`want_menu` 永远为 -1，
     表现为“读档后无法点击继续”（任何从标题 LOAD 的存档都会触发；普通对话存档也中招）。
  3. 存档发生在 `EV_MENU`（地图/道具等脚本菜单）时，菜单项（坐标/源矩形/悬停点击音/标签）未随存档保存，
     读档后同样空菜单。
- **修复**：
  - `engine.c`：`parse_title_item` 无论 `g_ti` 是否已有标签，都在当前菜单中登记/更新 `kind=2` 项。
  - `engine.c`：`vm_deserialize` 提交状态时调用 `vm_menu_clear()` 并清零 `g_glow_cb/cd`，不再继承读档前的菜单残留。
  - 新增存档尾部菜单块（`MKMU` magic）：序列化 `g_menu_pending/waiting/next_slot/glow` 与全部 `MItem`（类型、目标/源矩形、
    special/slot/has_slot、label/hover_se/click_se/text）；`vm_menu_serialize/deserialize` 挂在 anim 块之后。
    旧存档无此块时，EV_MENU 存档用 `vm_menu_restore_fallback()` 从 `g_ip` 前连续的 `G10/0x29/0x2b/0x32/0x33/0x34`
    定义指令重新解析菜单。
- **验证**：
  - 标题→LOAD→槽 0→点击对白：`EV_MENU start nopts=5` 正常，读档后点击依次推进 `N0_1004_010` 对白。
  - `N1_0030_012` 选择支处 QSAVE→QLOAD：菜单恢复 2 项，点击「受け入れる」执行 `ser_003` 并回到选择支循环；
    旧格式 EV_MENU 存档（无菜单块）也能由 fallback 重建 3 项并点击生效。
  - `N0_0040_010` EV_CHOICE 存档读档点击选项：正常进入对应分支 `N0_0040_012`。

## config 分辨率切换 / 全屏与通用窗口缩放 (v2.7)

- **配置来源（全部读取游戏配置，无硬编码分辨率）**：`[GAMESYSTEM]`
  - `DEF_WINDOW_WIDTH/HEIGHT`（逻辑画布 1280x720，与原版一致）；
  - `DEF_WINDOW_N_STAT00..`（4:3 スクエアモニタ用：800x600 / 1024x768 / 1280x960）；
  - `DEF_WINDOW_W_STAT00..`（16:9 ワイド用：960x540 / 1024x576 / 1280x720）；
  - `DEF_WINDOW_N_DEF_STAT` / `DEF_WINDOW_W_DEF_STAT` 作为列表缺失时的回退；
  - `WINDOW_MODE=<group>,<index>`（exe 0x458dcd 写入 `[5a6baf]/[5a6bb0]`，group 0=4:3 / 1=16:9，
    index 为对应列表项；本作默认 `1,0` = 960x540 宽屏窗口，与 readme 初回启动一致）；
  - `WINDOW_WIDE_MODE`（为 0 时不选宽屏组）。
- **SYSTEM 第一页的三个部件（按 `SYSTEM_PARTS_*` 定义通用绘制/命中）**：
  - `S_SCREEN`：2 项 `ウィンドウ / フルスクリーン` → 设置窗口/全屏并立即应用到 SDL 窗口；
  - `S_NS_MODE`：3 项 4:3 分辨率（`DEF_WINDOW_N_STAT*`）；
  - `S_WS_MODE`：3 项 16:9 分辨率（`DEF_WINDOW_W_STAT*`）；
  - 与原版 exe `0x41e19a`（S_SCREEN 写 `[5a6bae]` 调 `0x456720`）及 `0x457400`
    （分辨率只在窗口模式生效、更新 `[5a6baf]` 组 / `[5a6bb0]` idx）行为一致：全屏下点击分辨率按钮会被忽略并提示。
- **显示实现**：保持 1280x720 逻辑画布，SDL3 `SDL_SetRenderLogicalPresentation(..., LETTERBOX)`
  按窗口/全屏实际尺寸等比缩放（4:3 分辨率下上下留黑边）；`display_apply()` 在启动读取设置后
  （`SDL_SetWindowFullscreen` / `SDL_SetWindowSize` + 居中）以及每次点击时应用。
- **鼠标坐标**：窗口缩放/letterbox 后，SDL 窗口像素坐标经 `SDL_RenderCoordinatesFromWindow()`
  转回 1280x720 逻辑坐标再参与所有 UI 命中；`SIM_INPUT` 注入反向用 `SDL_RenderCoordinatesToWindow()`，
  因此在任意分辨率/全屏下点击逻辑坐标都能命中。
- **持久化**：`<save_dir>/system.cfg` 新增 `SCREEN_FULL=0|1`、`SCREEN_GROUP=0|1`，原有 `NS_MODE` / `WS_MODE`
  分别保存两个列表的选择索引；下次启动 `display_apply()` 直接恢复。
- **调试**：`SIM_TRACE=1` 输出 `[display] N modes=... | W modes=...` 及
  `[display] mode=window|fullscreen group=normal|wide idx=.. res=WxH ... window=WxH output=WxH`。
- **验证**：默认启动 960x540；点击 1024x576 / 800x600 / 1280x960 / 1280x720 后窗口与截图像素尺寸同步变化
  （4:3 输出内容区 800x450 / 1280x720 等比，无裁剪）；全屏切换后恢复窗口仍回到所选分辨率；
  system.cfg 写入正确并在新进程恢复；960x540 下对白点击推进、系统菜单点击、存读档槽界面均正常。

## 高优先级缺失 opcode 实现 (v2.8)

- **离屏主帧缓冲重构**：主循环改为把整帧画到 1280x720 `g_frame_tex`，最后缩放呈现到窗口；
  由此任意时刻（`vm_next` 执行 G20/0x385 时）都能直接读回**上一帧**做 `capdata` 抓帧，读档槽缩略图、
  SIM_SHOT、震屏偏移呈现均保持原有分辨率/缩放行为。
- **G20/0x1FE**（EFX 覆盖层，1319 次）：`[tag u8][资产名]`；tag=5 显示、tag=0/`-` 清除。
  主循环在场景/立绘之上按资产元数据位置绘制（`Ecs_Navi_001..005` 等，实测 3 号计数图标显示在左上角）。
- **G20/0x1F4 / 0x1F5 / 0x1F7**（TIME HUD）：`0x1f4` 选图（`time_1_x_y`），`0x1f5` 首字节非 0 显示
  （`01 2d` 中 `-` 表示保持当前图）、0 隐藏；`0x1f7` 复位隐藏。按资产元数据贴到 (0,0)，
  实测 `90_MAP07` 显示「午前 Morning 行動回数」横幅与 5 个行动点。
- **G20/0x1FF / 0x200**（GLOW）：`0x1ff` `[mode u8][$var]`，仅 mode==1 时显示并从 `$tmp/$glo/$map/...`
  读取 0..100 的值；`0x200` 重新读取变量并刷新。当前以 TIME HUD 图层的金色加色发光叠加表现
  （强度随变量 0→100 从 8% 到 50%），不使用写死坐标；`vm_var_name_get("$glo040")` 通用解析变量名。
- **G20/0x190 / 0x191**（全屏闪光）：载荷 `[r,g,b,pad][d0 u16][d1 u16][d2 u16]`，按 淡入/保持/淡出
  毫秒包络叠全屏颜色层（如 `ff ff ff 00 0a 00 32 00 64 00` 白色、`ff 00 00 ...` 红色）；实测白色闪光帧正常。
- **G20/0x19A**（震屏）：载荷 `[mode u8][strength u8]`，主循环呈现时对整帧施加衰减 sin/cos 位移
  （强度 2 时约 16px、340ms）；实测 `N0_0030_030` 生效。
- **G20/0x0385**（抓帧）：`[slot u16]` 通过 `vm_set_capture_cb` 从 `g_frame_tex` 读回 1280x720 面，
  注册为 `capdata%03d` 背景纹理；`bg_available` / 背景切换 / `draw_bg_named` 支持该名称，
  并在 `MENU_DEF` 第一字段（如 `capdata200,Item_frame,Item_ico`）作为菜单底板绘制。
- **G10/0x0037**：读取 u16 存入 `g_item_cap_slot`（exe `[ebp+0x79c822]`，道具菜单路径使用），
  并提供 `vm_item_cap_slot()`；已配合抓帧/菜单背景路径。
- **G50/0x0037**：识别为空载荷帧同步/刷新标记（98 次，位于 0xcb 换立绘后、UI 调用前），不再落入未处理分支。
- **存档兼容**：`vm_serialize` 尾部追加可选 `MKGX` 块保存/恢复 EFX/TIME/GLOW/item 捕获槽；
  旧存档无该块时自动清空新状态、正常读取。实测在 TIME HUD 地图画面 QSAVE→QLOAD 后截图与存档前逐像素一致（md5 相同）。
- 验证回归：960x540 默认窗口下对白、地图选择（90_MAP01_01）、SYSTEM 页、存读档槽界面、Ecs_Navi 计数图标、
  TIME HUD、白色闪光帧、震屏帧、capdata200 抓帧与背景绘制均正常。

## G10/0x33 道具图标网格 / 0x34 图片部件 (v2.9)

- **按 16-bit key 解析 G10/0x33、0x34 载荷**（此前只用首字节，导致 `0x1010`、`0x2010`、`0x3010` 误判）：
  - `0x33/0x0010`：文本按钮 8×u16 + 标签（原有）；
  - `0x33/0x1010`：槽位锚点 `[槽位号 u16][x][y][...]`（`TakeItem00`/`UseItem00` 中 5 个锚点
    对应 Item_frame 顶部 5 个圆孔，x=523/615/707/799/891，y=137），不参与绘制，`$map[0..4]` 控制；
  - `0x33/0x0021`：道具图标定义 8×u16（源矩形 `sx,sy,w,h` → `Item_ico` 的 90×90 三态图标格）
    + 5 逗号字段 `卡片资源,悬停SE,卡片资源2,点击SE,目标标签`；图标按出现顺序循环分配到锚点
    （第 1..5 个副本 → 槽 1..5），菜单槽号从 5 起，正好对应脚本 `$map[5..54]` 的可见性表；
  - `0x34/0x2010`：图片部件 6×u16（目标 x,y、源 x,y、w,h），从 `MENU_DEF` 的 button 图集裁剪绘制
    （道具菜单的 ITEM / 侵食度徽章与底部道具说明卡，以及 2_Select 菜单上的两个小图块）；
  - `0x34/0x3010`：右键/未命中回退标签（`S_MAP`、`return999`、`RIGHT_CRLICK999` 等），保存但不绘制；
  - `0x34/0x2020`（图片按钮）、`0x34/0x2030`（变量数值文本）保持原解析。
- **图标三态渲染**：悬停/按下使用 `Item_ico` 纵向三行（源 y + 0/h/2h：普通暗色 / 悬停高亮 /
  按下高亮描边）；命中矩形即锚点 90×90；悬停/点击音效取图标项字符串中的 SE，点击跳转第 5 字段标签。
- **修复抓帧透明度**：`G20/0x0385` 从离屏帧读回的像素 alpha 可能为 0，导致 `capdata` 作为菜单背景
  绘制时完全透明（实时 CHARA/卡片穿透菜单底板）。抓帧时强制 alpha=255，`Item_frame` 的半透明黑底
  （alpha 77）与圆孔正确叠在抓取的场景上。
- 新增调试环境变量 `SIM_VARS="glo:110=5,glo:111=1,..."` 可在启动时预置变量（用于直接进入
  满背包道具菜单测试：`glo[110]` 数量、`glo[111..115]` 背包槽物品 ID、`glo[116]` 新道具 ID）。
- 验证：`TakeItem00` 满背包→交换菜单 5 个圆孔显示背包 5 件道具图标（源 90px 列对应物品类型）、
  ITEM/侵食度徽章与说明卡（按 `glo[116]` 分支正确取 `Item_ico` 卡片格）、悬停高亮/按下描边、
  点击图标跳转到对应道具确认标签（`rupobitan_01` 等）；`UseItem00` 同样显示 5 个背包图标并可点击
  进入「アイテムを使用しますか？」；`N1_0030_012` 选择支与 `90_MAP01_01` 地图菜单回归正常。

## 实机对照（Lutris GE-Proton11-14 抓屏）与存读档槽修正 (v3.0)

- 新增 `../ref_lutris/`：用用户 Lutris 的 `test` 条目（GE-Proton11-14-aarch64 + `/home/pda/.protonfix`）实机运行
  `冥刻学園受胎偏.exe`，通过 `spectacle -b -n -a -o` 抓取的 1280x720（1920x1080 下采样）参考画面：
  免责声明、标题、LOAD 第 1/2 页、オートセーブ页、データ削除确认框、实机三选项、右侧菜单、底部工具栏、
  SYSTEM 第 1 页；`compare_load_page1.png` 为修正前后对照。
- 实机抓屏复现方法：`lutris -b test` 生成 `/tmp/test.sh`（去掉 mangohud），追加
  `PROTONPATH=~/.local/share/Steam/compatibilitytools.d/GE-Proton11-14-aarch64` 与 `UMU_RUNTIME_UPDATE=0`
  （否则 umu-run 会选 11-19 并因 arm64 runtime 版本表报 KeyError），后台运行；输入用 `xdotool`，
  截图用 `spectacle -b -n -a -o out.png`（KWin Wayland 完整抓取 DXVK 输出）。
- 依据实机修正存读档槽界面：
  - 槽位编号：第 1..10 页分别为 001..010、011..020 … 091..100（原先误为 000..099）；
    `オートセーブ` 页显示 10 个自动存档槽 101..110（原先仅单个 998）；
  - 槽内文字改为实机三行布局并用 Noto Serif CJK：`No.%03d`（16px，dy+10）、
    日期 `YYYY/MM/DD HH:MM` 或空槽占位 `----/--/-- --:--`（20px，dy+27）、
    摘要最多两行 20px 行距（20px，dy+48），日期/摘要相对 `B_TEXT_POS` 右缩进 11px，摘要裁剪在槽框内；
  - 文字在普通/悬停/按下状态均保持白色（原先选中时变深色，与实机不符）；
  - `B_NEW_POS` 徽章：读取 `sys_load_button` 图集 (764,270,44,12) 画在最新存档槽 `dx+152,dy+11`；
  - 去掉实机不存在的底部操作提示行；槽位高亮只跟随鼠标悬停/按下，不再常亮第一个槽位。
- 对照确认已一致：免责声明/标题（均值差 ~2）、三选项界面（~5，字体差异）、SYSTEM 第 1 页、侧栏与底栏布局。
- 尚未复刻：データ削除二次确认对话框（"データを削除します。" YES/NO）——目前点 データ削除 仍直接删当前光标槽。

## データ削除确认框 (v3.1)

- 按实机抓图 `ref_lutris/real_load_delete_confirm.png` 复刻「データを削除します。」确认框：
  - 外框 `x=453..826, y=270..429`（1px #d8d8d8）；面板为垂直半透明渐变（alpha≈200/255，
    底色从顶部 0 线性升至底部约 89），透出下层存档列表；
  - 消息文字「データを削除します。」Noto Serif CJK 22px 白色，墨迹实测 `x=542..741, y=307..326`
    （实机 `x=541..742, y=306..327`）；
  - YES 框 `521..624 x 368..393`、NO 框 `655..758 x 368..393`（104×26，1px 边框，内填充额外
    半透明黑），标签 Noto Serif CJK 26px 白字、字距 YES 6.5 / NO 4.5，墨迹与实机逐像素对齐
    （`compare_delete_dialog.png`）；
  - 悬停/按下：按钮内填充变亮、边框变白（实机未抓到悬停态，按风格保持一致）。
- 交互流程按实机验证结果：
  - 点击 `データ削除` 进入/退出删除模式（armed 时按钮保持高亮态）；
  - 删除模式下点击有存档的槽位才弹出确认框（空槽提示无存档）；点 NO 只关闭确认框、
    保持删除模式（与实机先前观察一致）；点 YES 删除该槽 `savedata.%03d` + 缩略图并刷新列表；
    确认框打开时屏蔽下层按钮/槽位悬停高亮与其他点击；
  - ESC/右键：确认框打开时取消确认，删除模式下退出删除模式，否则关闭存读档界面；
  - 键盘 DEL/Backspace 也先弹确认框（针对光标槽）。
- 验证：模拟器删除流程（NO 取消→再选槽→YES 删除 No.003）后 `savedata.003` 及 bmp 被移除、
  列表显示 NO DATA；弹框区域与实机对照图 `ref_lutris/compare_delete_dialog.png` 一致。
- 另：本轮实机还抓到了道具/背包界面 `ref_lutris/real_item_screen.png`（G10/0x33 图标网格），
  可作为 v2.9 的实机参考。


## 标题画面顶部 [MAPMENU] 弹出菜单 (v3.2)

- 逆向确认标题画面鼠标移到顶部弹出的菜单来自 `[MAPMENU]` 配置 + 标题专用显示逻辑（G40/0x28/0x29/0x2a/0x2b 在 start/staffroll/end 里只维护相关状态标志）：
  - 资产：`sys_mode_menu_base`（1280x48，纯黑 alpha=179 的半透明顶栏）、
    `sys_mode_menu_button`（577x165，日文按钮三态行 セーブ/ロード/システム/タイトル画面/ゲーム終了/回想終了，
    源 y=66 起每态 +33，0 暗色常态 / 1 高亮悬停 / 2 按下）；
  - 配置：`MMB_WIDTH/MMB_HEIGHT` 与 `MMB_<ACTION>=enable,x,y,srcx,srcy,w,h`；
    实机抓图 `ref_lutris/compare_title_topbar.png` 验证标题页只显示 SYSTEM(x=543)/TITLE(x=649)/EXIT(x=793)，y=8；
- 实现（`main.c`）：
  - 仅在标题菜单状态（`vm_cur_script()=="start"` 且 EV_MENU、无 SYSTEM/存读档/Backlog 等浮层）且鼠标 y<48 时显示；
    离开顶部即隐藏；按 `sys_mode_menu_button` 三态绘制，悬停/按下高亮与按下弹起触发；
  - 点击系统：打开 SYSTEM 设置（第 1 页 一般設定）；点击タイトル画面：`g_want_title=1` 重入标题流程；
    点击ゲーム終了：`g_want_exit=1` 退出；
  - 顶栏区域消费鼠标点击，不影响标题菜单项；`SIM_INPUT` 可注入 `move:640,20` 验证。
- 验证：模拟器标题画面顶栏与用户实机截图对照一致（`ref_lutris/emu_title_topbar.png` / `compare_title_topbar.png`）；
  悬停 システム 高亮为三态亮字；点击システム打开 SYSTEM 第 1 页且顶栏消失；点击ゲーム終了日志
  `[mapmenu] click EXIT` 并退出；点击タイトル画面 `[mapmenu] click TITLE` 重入标题流程（attention/logo/start_title）。

## 标题界面清理 / 地图 HUD：体力槽 + use items / 侵食度 (v3.3)

- **标题画面无底栏/右侧菜单**：实机标题只有顶部 [MAPMENU] 弹出栏；`title_menu_state()`（EV_MENU + 当前脚本 `start`）
  用于从 `ui_active` 排除标题画面（侧栏立即收起、底栏不弹），并跳过 EV_MENU 的 `draw_bottom_toolbar()`。
  回归：标题页鼠标移到右缘/底部截图与基准逐像素一致；顶部菜单仍正常弹出。
- **G20/0x1ff / 0x200 实为精力ゲージ（体力槽）**（此前误实现为 TIME 图加色发光）：
  - 0x1ff mode=1 启用并读取变量（如 `$glo040`，0..100），mode=0/0x0f 关闭；0x200 刷新数值；
  - 资源取 `map_button`：框 `(200,0,323,46)` 画在 `(253,54)`；粉色填充条 `(200,46,261,14)`
    按 `round(261*val/100)` 裁剪画在 `(302,78)`（对齐实机抓图 `ref_lutris/real_map_hud_gauge.jpg`）；
  - 旁白文字显示期间（EV_TEXT 且文本可见）隐藏体力槽与 use items/侵食度 图标（对齐实机
    `real_map_narration.jpg`：只有冥刻 logo/行動回数/hex）；非文本状态（如 EV_WAIT）全部显示
    （对齐实机 idle 图：`compare_map_hud_states.png`）。
- **use items / 侵食度 常驻 HUD 按钮**：
  - `G50/0xca/0xcc` 解析 8×u16 存入几何（x,y,w,h = 628,20,100,100 / 784,20,100,100）；
    `G50/0xcb/0xcd` 开关按钮；之前 0xca/0xcc 被忽略；
  - `draw_vm_overlays` 在非文本状态用 `map_button` 的 100×100 格绘制（源 x=0/100，状态行 y=100 常态 /
    y=200 悬停；亮黄色描边与实机一致）；`draw_script_menu` 不再重复绘制 kind1 special 1/2；
  - `G50/0x12c` 实为鼠标指针传送（u16 x,y）：新增 `vm_take_cursor_warp()`，主循环更新 `g_mouse_x/y`
    并 `SDL_WarpMouseInWindow`；验证 `N1_0031_011` 旁白后脚本把光标移到 use items 中心 (678,70)，
    悬停态/体力槽显示与实机 idle 图一致。
- `Time00` 的 `time_6_5_0` 等选择依赖剧情变量（`$glo[5]=1`、`$glo[50]=5`、`$glo[30]=0` 等），
  非渲染 bug；用 `SIM_VARS` 可复现实机 HUD。
- 验证：`SIM_VARS="glo:5=1,glo:50=5,glo:30=0,glo:40=50,glo:111=4"` 跑 `N1_0031_011`：
  EV_TEXT 帧仅 logo+6 红药丸+灰 hex（无槽/图标），EV_WAIT 帧显示体力槽(50%)+use items(悬停)+侵食度，
  与实机两张图对照一致（`ref_lutris/compare_map_hud_states.png`）；标题顶部菜单回归 diff=0。

## 泛用性验证：另一款同引擎作品《巨乳エルフ母娘催眠》(v3.4)

用 `/mnt/E/PC/ルネ/巨乳エルフ母娘催眠/`（2018 版，GPT3.5 汉化 SRP.pac）做跨作品测试，发现
4 处与具体作品/版本相关的硬编码并改为通用实现：

1. **pac 索引名称宽度**：旧作 `namelen=16`（条目 28 字节），新作 `namelen=17`（条目 29 字节）。
   `engine.c` 原先写死 16/28，改为按头部 `namelen` 动态计算（`audio.c`/`grpimg.c` 本来已动态）。
2. **资源文件名大小写**：新作目录里是 `AGRD.PAC`/`MUS.PAC` 等大写，Linux 区分大小写导致全部资源
   pac 加载失败（`mus=0`、纯色底）。`grpimg.c` 和 `audio.c` 增加大小写不敏感路径回退（目录扫描）。
3. **文本编码**：旧作脚本为 CP932；新作汉化 SRP 的翻译文本是 GBK（未翻译的菜单串仍是 CP932，
   同一脚本内混用）。`engine.c` 的 `decode_utf8()` 改为：先按 CP932 严格解码，若出现非法序列或
   半角片假名占比 >20% 则改用 GBK 解码（`iconv GBK`，回退 GB18030），逐 token 自动判定。
   实测汉化包 7483/15962 个文本 token CP932 解码出错、GBK 0 错。
4. **GRP 图像新压缩格式 `0xa2`**（2018 版新增，旧版是 `0x01` 的 RLE）：
   - 32 字节头不变（canvas/rect/4 通道大小）；各通道块为
     `u32 sym_count, u32 block_len, u32 freq[256]` + Huffman 位流（LSB-first，频数建树）；
   - Huffman 输出再带 `u32 plane_size, u32 buf_len, u32 escape` 12 字节头 + 转义字节 LZSS
     （`esc, esc` 字面转义；`esc, dist, len` 回溯拷贝，`dist > esc` 时 `dist--`）；
   - `grpimg.c` 按头部第 2 字节分派：`0xa2` 走 `grp_decode_a2()`，其余保持旧 RLE。
   - 全流程 Python/C 双实现验证：logo/attention/title2 三通道解压后均为 921600 字节且输入恰好耗尽。

验证（新游戏，只读原目录；存档写到 `/tmp/erufu_save/`）：
- 标题画面：新格式背景+中文 logo 正常渲染，菜单 START/LOAD/EXTRA/QUIT/HOMEPAGE 正常响应；
- 开局 `90_01_opening → 00_01`：背景 CG、立绘/图层、BGM、SE、语音、GBK 中文对白与角色名正常；
- 选择支（`00_07` token28）：选项框与中文选项正常；SYSTEM 设置页、LOAD 存读档界面、标题顶部
  `[MAPMENU]` 栏均正常；
- 旧作《冥刻学園受胎偏》标题回归 diff=0（逐像素一致）。

参考截图：`ref_lutris/erufu/emu_{title,dialogue,choice,load,system,title_topbar}.png`。
已知未覆盖：新作自带的旧引擎原生存档（43KB `savedata.xxx`）与本模拟器 MKSV 格式不互通（读取会显示
unsupported save）；其它尚未遇到的 `0xa2` 以外新 GRP 方法/OP 分支待后续按需补。

## UseItem / status HUD 按钮与道具使用确认流程 (v3.5)

- **脚本问题结论（教程写死光标）**：`N1_0031_011`（TITLE「アイテム使用チュートリアル」）确实由脚本显式把鼠标
  光标传到 use items 按钮上——`[025] G50/0x12c a6 02 46 00` → (678,70) = use items HUD 矩形 (628,20,100,100)
  的中心；用完道具/跳出循环后 `[030] G50/0x12c 80 02 68 01` → (640,360) 屏幕中心。全 SRP 只有该脚本使用 0x12c。
  教程循环不停检查 `$glo[40]`（精力槽）是否 ==100，未满则在 90_MAP00（常驻 HUD）后 WAIT 1000ms 重复提示。
  点击 HUD 图标本身的动作由引擎固定实现：旧 exe 字符串 `miniscenario2`/`miniscenario3`
  (@0x4d7324/0x4d7314) 被 HUD 按钮回调直接作为脚本名调用（对应地图菜单里 label `UseItem`/`status`
  的 `CALL miniscenario2`/`CALL miniscenario3`）。
- **HUD 点击**（`main.c`/`engine.c`）：新增 `vm_call_script()`（等价 G10 CALL：压栈+切脚本），
  `hud_button_hit()` 在非文本/非菜单遮挡时命中 `G50/0xca..0xcd` 注册的两个 100×100 按钮，
  按下/抬起同按钮时分别调用 `miniscenario2`（UseItem）/`miniscenario3`（status），并消费点击不推进对白。
- **菜单内 kind1 special 按钮可见性修正**：此前被 `g_glow_cb/cd` 与 `$map[slot]` 双重误隐藏，
  导致地图菜单（`90_MAP01_01` 等）不显示 use items / 侵食度 按钮；special 按钮不受 `$map[slot]` 控制，
  也不受常驻 HUD 标志控制（地图菜单先清 cb/cd=0，再把同一按钮定义为 0x34/0x2020 菜单项）。
  `draw_script_menu` 用 `map_button` 100×100 格（x=0/100、row1 常态/row2 悬停）绘制它们，
  `draw_vm_overlays` 在菜单已含 special 项时不再重复画常驻图标。
- **道具确认画面（NARR + CHOICE 合并显示）**：`UseItem00` 的确认段是 `G00/0x00 NARR "アイテムを使用しますか？"`
  紧跟 `G10/0x14 CHOICE はい/いいえ`；实机两者同时显示。`vm_next` 新增 `next_is_choice()`：
  文本指令后若（跨过 LABEL）紧跟 CHOICE，则不单独等待点击，直接继续执行到 CHOICE，Event 保留
  speaker/text/voice；`main.c` 在 EV_CHOICE 有文本时同样绘制对白窗口/文字 + 选项框，并写入 backlog/播语音。
- **G10/0x37 菜单抓帧时机**：`G10/0x37` 只登记槽号；在玩家点选菜单项、`vm_menu_pick` 跳转之前才
  `on_vm_capture(slot)`（`UseItem00` 点道具时抓 `capdata001` 作为详情卡背景，`TakeItem00` 同理），
  不再出现点道具后道具栏背景消失的问题。
- 验证：
  - `90_MAP01_01`（带 `SIM_VARS` 道具）：use items/侵食度 图标可见（visible=4），点 use items →
    `miniscenario2` → `UseItem00` 道具栏叠在地图/`capdata100` 上；点道具 → 确认框背景为抓帧后的
    道具栏画面，详情卡/「アイテムを使用しますか？」/はい・いいえ 同屏；
  - `N1_0031_011` 教程完整链路：5 句旁白 → 自动传送光标到 (678,70) → 直接点 HUD use items 图标
    （`[call] host -> miniscenario2`）→ 道具栏 → 点第 1 个（`エリ先生の精力剤`，+50%）→ 确认 はい →
    `UseItem03` 把 `$glo[40]` 50→100 → 返回教程循环检测 ==100 → 传送光标回 (640,360) → 结束；
    确认画面与用户实机抓图对照 `ref_lutris/compare_item_use_confirm.png`，最终 HUD 满槽正常；
  - 旧作标题回归 diff=0；`UseItem00` 的「いいえ」返回道具栏逻辑按脚本跳转 map_item_use 正常。

## 杂项 opcode + OMAKE 画廊临时实现 (v3.6)

- **G00/0x14 MSG_FLAG**（start.txt 新游戏时）：不再落入文本解码产生空事件，按 exe 0x426547 清消息/历史元数据；
  **G00/0x51 TEXT_OP51**（Status00 尾部）：按 exe 0x4268ad 消费为空操作。
- **G50/0x04 已读登记**：`[on u8][name]`（如 `view_N0_0110_01`），维护双 flag 表（`[seen] name=1/0`），
  对应 exe 0x42dfa0/42dfd0/42e000/42e030，为画廊解锁提供状态（`vm_seen_get`）。
- **G50/0x12d 随机光标传送**：8 字节 `x,y,w,h`，随机 `(x+rand()%w, y+rand()%h)` 设置光标
  （exe 0x42c593 SetCursorPos 逻辑）；用于拒绝选项循环 `N1_0030_012`/`90_MAP06`。
- **G50/0x1e 随机值**：`rand() % n` 存内部值（`vm_rnd_val`，title/effect 调用）。
- **G10/0x07**（清零画廊输入字段）记录；**G10/0x5e 轮盘**：按 exe 0x427ec5 清立绘并读 `_roulette_select`
  入口名，视觉转盘待实机参考；当前先掷出 `$glo[0]=rand()%100` 让 `90_ROULETTE` 的奖励分支正常走通。
- **G40/0x3c / 0x46 / 0x3e OMAKE 画廊临时实现**：
  - `0x3c` 解析 4 个逗号分隔素材名（nodata,incomplete,page,page_on），清立绘、清条目；
  - `0x46` 解析 `type u16 + x1,y1,x2,y2 u16 + 名字串`：type1 导航按钮、type10 缩略图（fm_* 层名）、type2 菜单标记；
  - 每次循环末尾 `G10 GOTO` 让出 16ms 一帧（原引擎在 G40/0x3c 内部按帧阻塞/输入）；
  - `main.c` `draw_gallery()` 先绘制 `page_on` 整页素材（缺素材时回退底色），`vm_gallery_click()` 命中 type1 时
    写待跳转标签，下一次 `G10/0x01 GOTO` 优先跳转；`G10/0x28/0x29`（回 EXTRA 菜单）清除画廊状态；
  - 验证（旧作）：标题 → OMAKE → CG GALLERY 不再死循环刷指令，显示 `cgmode01_on`（page:1/4）；
    点 NEXT(801,638) → `CGMODE02` → 显示 `cgmode02_on`（page:2/4）；点 RETURN(640,638) → `MENU`
    → 回到 EXTRA MENU 且画廊层关闭。截图 `ref_lutris/emu_gallery_page1.png` / `emu_gallery_page2.png`。
  - **待实机参考再精修**：缩略图未解锁/半解锁的显示（并非直接显示 page_on 全彩？nodata/incomplete 贴放位置）、
    type10 点击后的全屏 CG 查看器、悬停/按下高亮、完成率数字（% 位置画面留空）、MUSIC/MEMORY/CHARACTER 页。
- 其余未完成记录：`G40/0x18`（通关引き継ぎ存档选择）、`G10/0x05/0x08`（内部 savedata.995~997 存取）、
  `G20/0x0008` FX 动画参数完整渲染、`G20/0x0066` dummy_button、轮盘视觉。

## 道具确认流程修正 / 道具详情卡悬停显示 (v3.7)

按用户 Lutris 教学录屏（2026-12-21_00-52-54.mp4）逐帧核对后修正：

- **点击道具后先文字、再选项**（撤销 v3.5 的 NARR+CHOICE 合并直出）：
  - 实机时序：click 道具 (t=20.77) → 底部显示「アイテムを使用しますか？」且无选项框 → 悬停/等待
    (2.8s) → 用户点击推进 (t≈23.55) → はい/いいえ 选项框弹出，提示文字仍保留在下方；点选 はい 后进入
    道具效果；
  - `engine.c`：移除 `next_is_choice()` 跳过；NARR/SAY 照常返回 `EV_TEXT` 等待点击；记录最近一次文本
    (`g_text_carry/g_carry_*`)，若下一条可执行指令（可跨 LABEL）就是 `G10/0x14 CHOICE`，把该提示文本/
    说话人带入 `EV_CHOICE`（voice 清空，backlog 去重不重复）；执行其他指令时清除 carry；存读档重置；
  - `main.c`：`EV_CHOICE` 已有文本时继续绘制对白文字（现为推进后的提示文本）+ 选项框；旁白无说话人时
    不再绘制 `sys_window_base` 深色窗带（实机旁白/提示只有阴影文字，窗口带仅 SAY 有），但保留右下角
    `CW_*` 点击等待动画（`draw_click_wait_anim()` 抽出，旁白与提示/选择态都绘制；实机录像中待机时
    右下角点阵持续转动）。
- **道具详情卡仅悬停显示**（用户澄清：不是自动反复闪烁，也不是旋转点阵，是鼠标放上去才出现）：
  - `draw_script_menu()` kind6 图标菜单：计算悬停中的有道具格子 `hov_item`；仅当 `hov_item>=0` 时取该
    道具的卡面资源（`G10/0x33 0x0021` 字段 0，如 `Item_04_1_0` = 643×127「エリ先生の精力剤」）绘制；
    位置按实机抓图逐像素对齐：水平居中 `(1280-643)/2 = 318`，`y = 308`；
  - 默认选中格（第一个可见道具槽）图标保持 hover 态（粉紫描边），悬停其他道具时高亮移到该道具；
    鼠标移开卡片即消失（对照 `ref_lutris/emu_item_card_hover_idle.png`、实机录屏 14.2-20.7s）。
- **确认教程循环行为**（`N1_0031_011` tokens 22-28）：推进旁白后脚本 `CALL 90_MAP00 → G50/0x12c 光标传送
  use items → WAIT 1000ms → GOTO LABEL01`，若 1 秒内未点 use items，循环自动再次显示同一旁白（“不点
  use item 就自动播放文字”）；`EV_TEXT` 期间 HUD 点击被屏蔽，第一次点击只推进文字，进入 `EV_WAIT` 的
  1 秒窗口后才能点 use items（“必须再点击才能去点 use item”）。日志验证：2301ms 推进 → EV_WAIT 1000ms →
  3304ms 重复 EV_TEXT。
- 验证：
  - `N1_0031_011` 注入：点道具 3900ms 后，4400ms 截图为「文字+道具栏+详情卡，无选项框」
    (`emu_item_prompt_text_only.png`)；4700ms 点击后 5300ms 截图为「文字+はい/いいえ+等待点阵+详情卡」
    (`emu_item_choice_after_click.png`)；点 はい → 精力槽恢复；点 いいえ → 返回道具栏
    (`emu_item_choice_no_back.png`)；
  - 卡片悬停/空闲对照 `emu_item_card_hover_idle.png`；
  - 旧作标题画面回归 diff=0；`N0_0040_010` 自动跑仍到达 CHOICE。

## CG 回想画廊：达成率 / incomplete / NO DATA / 悬停彩色 (v3.8)

按用户录屏（2026-12-21_01-20-34.mp4）与 2016 exe 逆向（0x440220 / 0x43f9c0 / 0x42e0e0 / 0x42dfa0）
复刻 CG GALLERY 的真实完成度逻辑与渲染：

- **已见标记表（配置驱动，去掉原先临时 g_seen 单表）**：
  - `cfg.c` 现在也保存无 `=` 的 key-only 行；`[HCG]` 1431 个 CG 变体名（`fm_XXX_YYYY`）载入表 A，
    `[HSC]` 86 个回想场景名（`N0_...`/`view_N0_...`）载入表 B；
  - 显示 CG：`G20/0x0000/0001/0002 BG` 解析到 `fm_*` 时自动置表 A 对应标记（exe 0x41a326→0x42dfa0）；
  - `G50/0x04 [on][name]`：先查表 A 命中则置/清 A，否则查表 B 置/清 B（exe 0x42be85 逻辑）；
  - `G50/0x03 [on]`：置/清 **两张表全部标记**（exe 0x42e130/0x42e160，EXTRA MENU 的
    `MEMORY COMPLETE 100%にする / 0%にする` 按钮）；原先误写为清 `$hsc/$cgv` 变量；
  - MKSV 存档尾部新增可选 `MKCG` 块（1431+86 个 0/1 标志），读旧档无此块不报错。
- **达成率**（exe 0x42e0e0）：`floor(已见 CG 变体数 / [HCG] 总数 1431 * 100)`；用 `sys_number`
  数字图集（0-9 各 20x26）按 `[VIEW] VIEW_CG_PERCENT=1,1031,86`（数字起点 x=1031,y=86，格式 `%3d`
  右对齐，前导空格占位）绘制；`達成率` 与 `%` 已烘焙在页底图中。
- **格子状态**（exe 0x440220）：脚本 `G40/0x3c` 给出 `nodata,incomplete,cgmodeXX,cgmodeXX_on`；
  `G40/0x46` type10 格的 names 列表总数 = 分母，其中已见数 = 分子：
  - `seen==0` → 整格画 `nodata` 资源（不透明灰纹 NO DATA 卡）；
  - `0<seen<total` → 灰阶底图 + `incomplete` 半透明暗纹叠层（alpha≈90/255）；
  - `seen==total` → 仅底图灰阶缩略图；
  - 左上角 `"%2d/%2d"`（例 `30/50`、` 1/ 1`）用 Noto Serif 12px 白色，位置 格左上+(10,10)
    （`[VIEW] VIEW_GRAPHIC_COUNT=1,10,10,12,0xffffff` 的 xoff/yoff/字号/颜色）。
- **悬停/翻页高亮**：
  - 鼠标悬停 `seen>0` 的格子（完整或 INCOMPLETE）→ 从 `cgmodeXX_on` 裁出同格彩色缩略图覆盖，
    INCOMPLETE 的叠层与计数仍保留；`seen==0` 的 NO DATA 格悬停不变；
  - 鼠标悬停 type1 导航按钮（PREVIOUS/RETURN/NEXT 的 `G40/0x46` 矩形）→ 从 `cgmodeXX_on` 裁出
    同矩形高亮（白字/白箭头）；
  - `cgmodeXX` 整页底图（含标题、達成率/% 标签、导航灰字、page:X/4）全屏绘制。
- 验证：
  - 模拟器 page 4/4 零进度（`SIM_CG_FIRST=0`）与实机 page 4 抓帧逐像素对照（除达成率数字 0 vs 30
    外）均值差 ≈4.4（与视频压缩基线相当），见 `ref_lutris/compare_gallery_page4.png`；
  - `SIM_CG_FIRST=430` → 显示 30%；470 → 32%；1431 → 100%（`%3d` 三位数字对齐）；1431 全部
    格子无叠层、分子=分母；`G50/0x03` 经 EXTRA MENU 100% 按钮路径触发 `[seen] all flags=1`；
  - 悬停 INCOMPLETE 格显示彩色图 + INCOMPLETE + 计数；悬停 NO DATA 保持 NO DATA；悬停完整格彩色
    （`ref_lutris/emu_gallery_page2_incomplete_hover.png`、`compare_gallery_page2.png`）；
  - 自动标记：运行 N0_0010_010 显示 `fm_001_0001` 后存档 `MKCG` 中首项变 1；100% 存档再 QLOAD
    后进入画廊仍为 100%（MKCG 持久化正常）；
  - 旧作标题/道具确认流程回归通过。
- 备注：页面格子分母与实机录屏逐格核对一致（如 page1 `1/1,2/2,7/7,...,50/50,32/32,47/47,26/26,
  21/21,34/34,35/35,22/22,12/12`；page2 `17,11,8,33,39 / 9,51,11,6,12 / 36,31,14,13,11 / 6,27,52,24,8`）。
  尚未做：点击已解锁缩略图后的全屏 CG 查看器、MEMORY/HSC 回想页渲染（表 B 已就绪）。

## 地图存档 / 右键返回 / 精力槽补间动画 / 侵蚀度模态 (v3.9)

按用户实机反馈（Lutris 录屏 `2026-12-21_01-06-17.mp4` 逐帧测量）修正四处交互：

- **地图画面下可存档**：右侧边栏 / 底部工具栏的激活条件（`ui_active`）原先只含
  `EV_TEXT/EV_CHOICE/EV_MENU`，地图 HUD 的 `EV_WAIT` 状态无法弹出 → 移到右缘无 SAVE、
  移到底部无 Q.save。现加入 `EV_WAIT`（仍排除标题、浮窗、画廊、模态状态）；底部工具栏
  `draw_bottom_toolbar` 与栏内按钮点击也接受 `EV_WAIT`。验证：`N1_0031_011` EV_WAIT 地图
  移鼠标到右缘弹出 SAVE/LOAD/SYSTEM/TITLE/END，点 SAVE 打开第 1 页槽位；移到底部弹出
  `Q.save/Q.load/system/log/...`。
- **道具栏右键返回**：`G10/0x34 0x3010` 回退标签（`g_menu_miss`，UseItem00 列表为 `return999`、
  确认流程为 `RIGHT_CRLICK999`、TakeItem00 为 `690`/`irekae`）之前只保存未使用。新增
  `vm_menu_back()`：右键命中 `EV_MENU` 时跳回退标签并清菜单；同时 `EV_MENU` 的按下/抬起
  现在仅左键触发，右键不再被当成点选菜单项。验证：教程打开道具栏后右键 → `[menu] back ->
  return999` → 回到地图 HUD。
- **精力槽 2 秒补间动画**（G20/0x200）：实机测量 50→100 在 ~2.0s 内线性增长（逐 0.25s 采样
  fill 57.5%→69.7%→82.2%→95.0%→100%），100→75、75→50 同样以 ~2s 过渡；exe 0x457c30 在
  refresh 时 `0x4172b0(0x7d0)` 启动 2000ms tween。engine.c 新增 `g_glow_disp/from/t0/dur/anim`，
  `vm_glow_value_f()` 输出插值；`G20/0x0200` 目标变化时从当前显示值启动 2000ms 线性补间；
  `G20/0x1ff mode=1` 重新初始化时若补间正朝同一目标运行则不打断（对齐 90_MAP06 扣 25 后
  立即重绘地图仍平滑），否则快照到当前值。main.c 填充宽度改用 float。验证：教程使用精力剤
  截图 6.3/6.8/7.3/7.8/8.3s → 57.5/69.7/82.2/95.0/99.9%。
  （教程后地图移动 90_MAP06 每次 -25：100→75→50 现在也平滑过渡，不再突然显示半槽。）
- **侵蚀度（status）界面模态**：`miniscenario3` 末尾 `G10/0x08 arg=3`（内部存档 savedata.995）
  处原先直接继续结束，父脚本 90_MAP06 的 `GOTO MAP06 → BG bl` 立刻清掉 0x6e 剪影造成
  “点开自动关闭”。新增 `EV_STATUS` 事件：引擎在 arg=3 处返回模态事件，main 中右键（或 ESC）
  才关闭；关闭走 `vm_status_close()`（清 `Sishokudo*` 动画层并弹出 miniscenario3 调用帧），
  HUD 点击路径在关闭后恢复点击前的 EV_WAIT 剩余等待时间。模态期间隐藏全部 HUD（含 TIME
  叠层 logo/行动回数/道具圆圈），只显示场景 + 剪影。验证：`90_MAP06` 点 status → 3s 后仍为
  剪影界面（无 HUD），右键 → 回到带角色缩略图的地图选择菜单；`N1_0031_011` EV_WAIT 点
  status → 剪影保持，右键 → 剪影消失回到地图（1s 计时结束后按原循环重新提示旁白）。
- 关于教程循环（N1_0031_011）：`EV_TEXT` 期间 HUD 隐藏（实机 `real_map_narration.jpg`），
  点击推进后 `90_MAP00` 显示 HUD + `G50/0x12c` 把光标送到 use items，随后 `WAIT 1000` →
  `GOTO LABEL01` 重发同一旁白——确为原脚本的循环提示逻辑，非模拟器引入；不点按钮时旁白
  每秒重发、点击文字后再点 HUD 图标才打开道具栏与实机录像一致。

## TWB 按钮组泛化：2018 版顶栏悬停菜单 + 常驻底栏 (v3.10)

问题：新作《巨乳エルフ母娘催眠》2018 版 [MESSAGEWINDOW] 的布局与 2016 旧作不同，原实现把
`TEXT_BUTTON_TYPE_01` 固定当右侧竖栏、`TEXT_BUTTON_TYPE_02` 固定当底部悬停工具栏，导致
顶栏菜单被当成右侧栏锚到屏幕底部弹出、TWB group 0 常驻工具栏被忽略。

- 配置差异（srp.pac 尾部 token 化配置）：
  - 旧作：`TEXT_BUTTON_TYPE_01=3`（TWM_01 126x720 → 右侧竖栏，TWB group1），
    `TEXT_BUTTON_TYPE_02=4`（TWM_02 1280x78 → 底部悬停滑出栏，TWB group2）。
  - 新作：`TEXT_BUTTON_TYPE_01=2`（TWM_01 1280x48 → 顶部悬停栏，TWB group1：
    SAVE/LOAD/SYSTEM2/TITLE/EXIT/SCENE_BACK，坐标 y=8，图集 `sys_window_button0<style>` 源行
    sy=66/99/132 三态），`TEXT_BUTTON_TYPE_02=0`（TWB group0 常驻工具栏：QSAVE/QLOAD/BACKLOG/
    AUTO/SKIP/VOICE/BGV_FLAG_CHANGE/SYSTEM/CLOSE，坐标相对消息窗画布 (MW_DRAW_POS_X,MW_DRAW_POS_Y)，
    实机落点 y=691；底框 `sys_window_frame` 以 place 元数据落在 (584,690) 696x22）。
- main.c：新增 `load_top_buttons()`（type2 顶栏，悬停 y<TWM_HEIGHT_01 显示，背景 `sys_window_menu_a`
  1280x48，按钮三态裁剪）、`load_persistent_buttons()`（type0 常驻栏，背景 `sys_window_frame`，
  压在 MW 画布上）、`draw_top_hover_menu()` / `draw_persistent_toolbar()`、`ptb_hit/top_hover_hit`、
  `ext_twb_allowed()`（排除标题/浮窗/画廊/EV_STATUS/EV_END）、`twb_action()`（SAVE/LOAD/SYSTEM/
  TITLE/EXIT/QSAVE/QLOAD/BACKLOG/AUTO/SKIP/VOICE 等）。CLOSE 与 SCENE_BACK 在 2018 实机该状态
  不显示（对照抓图底栏无 CLEAR），暂不绘制；旧作 type3/type4 逻辑保持不变，group2 无按钮时禁用
  旧悬停栏。
- 验证（只读运行新作）：`[menu] top hover menu h=48 buttons=5` / `persistent toolbar buttons=8`；
  `90_01_opening` 开场对话顶部悬停显示 セーブ/ロード/システム/タイトル画面/ゲーム終了，底栏显示
  Q-SAVE Q-LOAD BACKLOG AUTO SKIP VOICE [BGV图标] BGV SYSTEM 与银色边线黑条，位置与用户实机截图
  一致；点顶栏「セーブ」打开存档界面（`[twb] action=SAVE`），点底栏 AUTO 触发 `[ui] action=AUTO`；
  旧作 90_MAP06 右侧竖栏 SAVE/LOAD/SYSTEM/TITLE/END 回归正常。

## 官方旧作存档格式对齐（42,631 字节）(v3.11)

- 逆向 exe `0x4527f0`（写）/ `0x452e80`（读）的 16 段 fwrite：旧作官方槽存档固定 42,631 字节：
  `0x0000` 头（SYSTEMTIME 16B + CP932 摘要@0x10 + `$glo[256]`@0x190 + `$map[100]`@0x290）、
  `0x02f4` 当前脚本帧（name[128]+ip/prev/x）、`0x0380` u32=1、`0x0384` 20 个调用栈帧（140B/帧）、
  `0x0e74` 场景块（BG 名@+0，10 个角色层记录@+0x1806 每 0x4ce）、`0x5686` 15×0x80 角色槽、
  `0x5e06` 6×0xd4 音频通道、`0x62fe/0x724e/...` 引擎默认表（`time_*` 等）。
- `main.c` 现在**默认写出官方格式**：内嵌 `official_tmpl.inc`（由干净官方存档清空动态块得到的
  静态引擎表模板），运行时写入 SYSTEMTIME、UTF-8→CP932 摘要、`$glo/$map`、当前脚本 PC/调用栈、
  BG 名、BGM 名；缩略图改为 24-bit BMP（27,702 字节，与官方 `savedataNNN.bmp` 一致）。
- 读档与槽位列表识别官方存档：大小为 42,631 且非 MKSV → `vm_official_restore()` 恢复变量、
  当前脚本（`ip=f1`，即最后执行的 token，使 `vm_next()` 重新发出当前对白/选择支）、调用栈、BG、BGM；
  `peek_slot()` 解析 SYSTEMTIME 与 CP932 摘要供 LOAD 界面显示。旧 MKSV v5 存档仍可读取。
- 验证：官方 `savedata.009` 载入后显示 `N0_0100_013` 旁白与 BG0400_g，`savedata.101` 载入后
  直接显示 90_MAP08 的「リオの後を追いかける/玲奈を慰める」选择支（6 层栈恢复）；LOAD 列表正确
  显示官方槽的日期与摘要；本模拟器 QSAVE 输出 42,631 字节 + 27,702 字节缩略图，十五条帧并可由
  新进程 QLOAD 回读（script=start ip=17 bg=attention）。
- СК: 尚未解码场景块角色层记录/15×0x80 角色槽/音频参数/默认表动态字段；写出的存档这些块使用模板默认，
  本模拟器的动画层未写入；官方 exe 完整还原角色立绘/特效/SE 仍需继续逆向。

## 教程等待期间连点不再跳过 2s 精力槽补间

- `EV_WAIT` 原先鼠标左键/空格会置 `want_advance=1` 立即跳过；使用道具后 `WAIT 2000ms`
  被连点跳过时，`N1_0031_012` 会在精力槽补间刚开始（50%）就进入，造成“补满后仍显示一半”。
  现在点击/键盘不再推进 `EV_WAIT`（skip 模式仍可跳），2000ms 等待必然让 50→100 补间跑完。

## 官方存档帧/栈结构继续逆向 (v3.12)

- `0x4527f0` 写出的 `0x02f4` 记录 = VM 对象 `+0x7a060f` 当前帧（`+0x0c` 起 0x8c 字节）：
  `char script[128]; int pc; int prev_pc; int extra;`。主循环 `0x425f74` 在执行前把
  `[VM+0x8c]`(pc) 复制到 `[VM+0x90]`(prev_pc)，所以静态存档常看到当前 90_MAP08 为 `(250,249,1009)`。
- `0x0380` 的 u32 来自 `VM+0xb90`，是 20 帧数组 `VM+0xa0`（文件 `0x0384`）的**有效深度**：
  `0x42d360` 压栈（depth>=20 失败，复制当前帧到 `stack[depth]` 后 depth++），`0x42d3b0` 取
  `stack[depth-1]`，`0x42d3f0` 弹栈；`0x4275fa` 会把 depth 清 0。官方档 depth 都是 1 时，
  `0x0384` 后面多个非空帧只是之前更深调用留下的陈旧内存，不可当活动栈恢复。
- 已修 `engine.c`：官方读档只恢复 `0..depth-1`（savedata.101 从错误的 6 帧变为 1 帧，选择支仍正常）；
  写档把 `g_sp` 写入 `0x0380` 且只写有效帧。
- 尚未完全解码：帧第 3 字段 `extra`（唯一写入点 `0x42bf04`，低 16 位来源待查）；栈帧里
  `(15,61,0)` 的第二字段 61 与调用点 14 不符的原因；以及 `0x0e74` 场景块、角色槽、音频参数、默认表字段。

## 官方旧作 exe 实测：能读取本模拟器写出的存档 (v3.13)

之前“点击 LOAD 后窗口 unmapped / swapchain error”是流程问题，不是存档格式问题：在启动弹窗
「ディスプレイ設定を行いますか？」里点了「はい」（或进入 Monitor Setting）会重置显示/渲染设置，
导致 DXVK swapchain 失败。遇到两个确认弹窗（ディスプレイ設定／次回起動時にも表示しますか）都选
**いいえ**，即可正常进入标题并 LOAD。

实测（`/tmp/offtest`：官方 `冥刻学園受胎偏.exe` + 原 PAC 符号链接 + GE-Proton + `.protonfix`）：
- `savedata.001`（模拟器读官方 001.orig 后 QSAVE 写出；cur `N0_0100_010` (128,127,26)、depth=1、
  BG0400_g、双角色层、BGM06、32 字节 CP932 摘要、27,702 字节 24-bit 缩略图）：官方 LOAD 列表正常
  识别槽 No.001（日期 2026/12/21 4:27 + 摘要 + 缩略图），读取后正确显示教室背景、两名角色与旁白
  「やはり２人とも妖しい微笑を浮かべ…」，点击可继续到下一句。
- 教程存档（直接由模拟器 N1_0031_011 场景写出；BG0100_g、HUD 满精力槽/道具/侵蚀度/行动次数）：
  官方 exe 正常读取并显示地图+完整 HUD+旁白，点击推进到道具菜单（绿色药瓶），官方随后自己写出
  `savedata.996` + `capdata100.cap`；模拟器回读该 `savedata.996` 也能显示同一段旁白。
- 用最新代码（`extra` 已填事件 ID）重新 QSAVE 的存档再次实测官方 exe 读取成功。

帧第 3 字段 `extra` 语义已确认：**脚本事件 ID** = 脚本首指令 `G50/0x14` 的 u16 载荷（字节 nibble
swap 后小端）。官方样本：`N0_0100_013` = (16,15,29) 对应首指令 `hex=1d 00`；`N0_0100_010` =
(128,127,26) 对应 `hex=1a 00`；`90_MAP08` = (250,249,1009) 对应 `hex=f1 03`。`engine.c` 的
`official_script_evid()` 已按此写入当前帧与每个有效栈帧（实测 `N0_0100_010` 现在写出 extra=26，
与官方一致）；旧版 extra=0 的存档官方 exe 也能读，说明该字段不阻塞加载。

仍未完全解出的仅剩：栈帧第二字段语义（如 `90_00_N0` 活动帧 `(100,62,0)` 的 62、`90_02_n2`
`(15,61,0)` 的 61，不总等于标签/调用点，且可能超出该脚本 token 数）、以及场景块角色层记录内部分参数/
15×0x80 角色槽/音频通道参数字段。但官方 exe 已能接受当前写出值并完整运行与继续存档，故存档互通
已验证成立。

## 角色层 / 音频通道字段解码与剩余 opcode 导入 (v3.14)

### 场景块 `0x0e74`（450×41 字节，15 组×30 条）
- 场景块并非单独 BG 名+actor 块，而是 `exe E+0xe6fae` 的 450 条 41 字节场景记录完整快照
  （15 组×30 条；组 0..4=背景层，组 5..14=10 个角色层槽；组 i 与角色槽 i 对应）。
- 41 字节布局：`name[32]`、`+0x20 u8 flag`、`+0x21 i32 xoff`、`+0x25 i32 yoff`。
- 记录由 `0x41a0e0` 写入/解析；写档函数 `0x4527f0` 直接从内存中的 450 条记录快照到 `0x0e74`。
  - 组 5..14（角色层）：`+0x21` 由 `0x41a2d0` 设值 `((1280 - sprite_width)/2)`；这里读
    自 `word[this+0x2aa5e0]=1280` 与角色表 `this + slot*0x2c + 0x25bb0` 的宽度；`+0x25`
    取 `[this+0x7a11f3]`（存档中恒 0）；`+0x20` 为层标志（存档中恒 0）。
  - 例：C08c 宽 743 → xoff (1280-743)/2=268=0x10c；C08b 宽 601 → 339=0x153；
    C03a 宽 659 → 310；C05a 743 → 268；C02a 841 → 219；C06a 753 → 263；C08g 701 → 289。
- 0x434e00 逐组读取 15 条记录，0x433e40 将 chunk6 transform 拷入层对象后执行 `x += xoff`,
  `y += yoff`，并将 `+0x20` 存到层对象 `+0xa0`。

### 角色槽 `0x5686`（15×0x80 = exe 0x418510 快照）
- 由 `0x415fe0(E+0x570be + i*0x9884,0,1)` + `0x418510(obj, dest)` 从对象 `+0x104` 起拷贝
  0x80 字节，对应 15 层 transform：
  - `+0x00 f32 x`, `+0x04 f32 y`（角色位置，相对中心偏移）
  - `+0x18 f32 sx`, `+0x1c f32 sy`（缩放）
  - `+0x20..+0x37` 6 个 f32 恒 1.0
  - `+0x4c u32 图像 canvas 宽`, `+0x50 u32 图像 canvas 高`（槽0 为 BG：1280×720；
    角色 C08c 743×2048、C08b 601×2048）
- 已在 `engine.c` 增加 `vm_set_asset_size_cb`：`main.c` 通过 `ui_chara_layers` +
  `ui_tex_get(layers[0])->cw/ch` 查询真实尺寸；G20/0x6e 设置时自动填 `img_w/img_h`、
  `rec_xoff=(1280-img_w)/2`；官方读档恢复记录/槽字段；QSAVE 写回相同值与真实 `w/h`。
- 验证：读官方 `savedata.001.orig` 后 QSAVE，角色记录尾字节与官方逐字节一致
  （g6 `00 0c 01 00 00 00 00 00 00`、g7 `00 53 01 00 00 00 00 00 00`），槽宽高
  恢复为 743×2048 / 601×2048（不再硬编码 C08b 也 743）；同场景官方截图与模拟器截图
  0 像素位移。

### 音频块 `0x5e06`（6×0xd4 = 通道对象 E+0x79c883 stride 0x106 的前 0xd4 快照）
- 通道记录从对象 +4 开始：`name[192]`、`+0xc0 u32=1`（初始化标志）、
  `+0xc4 u16 kind`（0=停止/空，1=SE/语音/系统音，4=BGM）、`+0xc8 u32 volume`、
  `+0xcc u32 pan`、`+0xd0 u32 freq`。
- 音量换算（exe 0x4510e0）：`percent = (dB + 5000) * 0.0002 * 100 =
  (dB+5000)/50`，-10000=静音哨兵；官方默认 BGM `0xfffff735`(-2251≈55%)、语音
  `0xfffffe0b`(-501≈90%)、SE `0xfffffc17`(-1001≈80%)；BGM 频率 `0xac44=44100`。
  通道1（语音）与其他通道音量不同，ch5 固定 `sse_002` kind=1。
- `engine.c` 写档按此填 ch0 BGM/其余通道默认值，并仅在 ch0 kind=4 时恢复 BGM；
  QSAVE 与官方逐字段一致（仅“正播放的一次性 SE 名”不跟踪，写空）。

### 补齐 opcode 导入
- **G10/0x05** 条件返回（exe 0x426b79）：用 `cond_eval` 判定，真则 `stack_pop()` 返回
  上一层、假继续下一条；已用 `miniscenario2` 验证 cond=0 继续、glo255=1 时 cond=1 RET。
- **G20/0x66 dummy_button**：解析 `[u16][u8][5×i16][name@+13]`，layer=`payload[6]+5`
  （TakeItem00/miniscenario2 中为层5 `dummy_button`）；无视觉/资源，记录 trace。
- **G30/0x65**（2018 引擎）：停止语音/循环通道 → `SND_VOICE_STOP`；
  **G30/0x196**（2018 引擎脚本 415 处）：`[00 00][0x270f] + SE名@+4` → 按 `SND_SE_PLAY`
  播放（如 `SEH_F_02_L11_` 等）。
- **G40/0x28/0x29/0x2a/0x2b/0x2c/0x18**（exe 0x42b680 跳转表）：
  - 0x28 开关对象 0x200101（`0x7a05b5`）；0x29 开关 0x200102（`0x7a05b9/bd/c1`）；
    0x2a 非零带 `[on][bank][idx u16]` 条件（0x42dc60 变量比较）启用 0x200102；
  - 0x2b 反相设置 `0x5a6c16`（payload 1→0，0→1）；0x2c payload 1/2 在淡入淡出完成后
    关闭 0x200101/0x200102；0x18 进入引き継ぎ存档选择（置 pending 标记）。
- **G00/0x02..0x06** 均由文本分支处理为 SAY/NARR（0x02 旁白、0x03/05 带语音、
  0x04 主人公、0x06 特殊文本）；盘点后旧作/新作脚本中已无完全未识别的 opcode。

### 仍属部分/待补
- `G10/0x08`：arg3 仍返回状态画面模态，arg1/2 仅记录 `savedata.997/996/995` 目标，未真正
  落盘内部快照（模拟器流程不依赖）；`G10/0x07` 仅记录复位。
- `G40/0x18` 引き継ぎ存档选择器仅置 `g40_inherit_pending`，未绘制独立选择 UI。
- `G40/0x2a` 条件按模拟器变量库近似（bank/idx 仍可能与 exe 0x42dc60 参数语义有差异）。
- 调用栈帧第二字段语义、场景记录 `+0x25` 非零情况（官方恒0）、正在播放的一次性 SE/语音名
  尚未写入音频快照。


## 内部快照写盘 (v3.15)

- 按 exe `0x4527f0`（内部存档写函数，`ret 8`：arg1=槽位，arg2=0 普通 `savedata.%03d` / 1 `inheritdata.%03d`）实现内部快照归档：
  `savedata.995/996/997` 与普通槽位同为 42,631 字节官方格式，但不生成缩略图，也不进入 LOAD 列表。
- `main.c` 抽出 `write_official_slot_file()` 与 `save_summary_text()`，普通存读档和内部快照共用同一套头/CP932 摘要/`vm_official_fill()`；
  新增 `save_internal_snapshot(slot, ev)`。
- 接入时机与官方前置快照一致：点击地图 HUD 的 UseItem 按钮进入 `miniscenario2` 前写 `savedata.996`，
  点击 status 按钮进入 `miniscenario3` 前写 `savedata.995`（`997` 预留）。trace 输出 `[snapshot] internal save slot=... ok=...`。
- 验证：教程地图 HUD 分别写出的 `savedata.995` / `savedata.996` 均为 42,631 字节，当前帧/变量/BG 与点击前一致
  （如 `N1_0031_011 (28,27,57)`、`$glo[40]=50`、`BG0100_g`）；普通 QSAVE 回归正常（42,631 字节 + 27,702 字节 BMP）。
- 尚未完成：`G10/0008` 的读档恢复分支（对照 `0x452d00` 读回 `995~997` 的 VM/场景状态）与状态画面联动。


## 剩余部分实现项全部关闭 (v3.16)

- `G10/0008` 内部快照回读：`main.c` 的 `on_internal_load(slot)` 读取 `savedata.995~997` 并调用
  `vm_internal_restore()` 恢复 `$glo/$map`、BG、TIME、BGM；arg=3 仍返回 `EV_STATUS` 保持剪影模态与调用栈。
- `G40/0018` 引き継ぎ存档：新增 `EV_INHERIT` 阻塞事件；`draw_inherit_ui()` 绘制 5×2 槽位（`inheritdata.%03d`），
  支持鼠标/方向键/Enter/ESC；选择后写出官方 42,631 字节继承档并 `vm_inherit_resolve()` 继续脚本。
- `G40/002a`：按 `0x42dc60` 修正为 `$var[bank][idx] == 0` 判真（置 `g40_bd`，否则 `g40_c1`）。
- `G10/005e`：摇出结果后返回 1500ms `EV_WAIT`，`draw_roulette_ui()` 绘制旋转数字轮盘与结果。
- `G20/0066`：解析后置 `g_dummy_block` 透明阻挡，HUD/画布点击被屏蔽；BG/`0x0c8`/`0x0cb` 清除时复位。
- `G20/0008`：FX 时长取参数 5（`title1=10000ms`、`eyecatch=2000ms`），高图纵向平移/普通图淡入按该时长执行。
- `G40/003c/0046`：画廊 modal 状态下主循环消费输入并阻塞推进；新增 `g_gal_view` 全屏 CG 查看器，
  已读格点击打开，点击/左右键切差分，右键/ESC 返回。
- `G10/0007`：对齐 `0x4275fa`，清 `g_sp` 与菜单等待状态；`G00/0014` 清 carry 文本元数据。
- 验证：教程 HUD status 写入 `savedata.995` 后 `G10/0008 arg=3` 回读 `loaded=1` 且剪影模态保持；
  UseItem 写 `savedata.996`、遇到 `dummy_button` 阻塞层并正常进入 UseItem00；`90_05_end` 到 `G40/0018`
  显示继承槽位并写出 `inheritdata.002`；`90_ROULETTE` 显示 1500ms 旋转轮盘；`view` 正确建立画廊格。
  README 进度表已更新为 88/88 完整实现。


## 轮盘 / 画廊 UI 对齐官方原版 (v3.17)

- 直接运行官方旧作 exe（`/tmp/offtest` + xclick 窗口级点击）抓取 EXTRA → CG GALLERY 参考：
  - 锁定页 `cgmode01` + 每格 `nodata` 与模拟器原实现一致；100% 解锁后底图缩略图、达成率 100%、page:1/4、
    PREVIOUS/RETURN/NEXT 与原实现吻合。
  - 官方格子进度文字为 `seen/total`（无补齐空格），已改 `%d/%d`。
  - 官方点击已读格进入**纯全屏 CG、无任何提示文字**的查看器；模拟器改为 `ui_file_layers("fm_*")`
    分层拼接全屏绘制，单差分点击/右键/ESC 关闭，多差分点击/左右键切换；实测首格画面与官方查看器截图逐像素一致。
- 轮盘参考 `_roulette_select` 宏：`G_Roulette01=roulette01`（644×484，扇区标 -5/-10/-15/-20）、
  `G_Roulette02=roulette02`（24×202 指针）、`G_Roulette_Pos=576,106`、`ClickStartWait=1500`。
  已用 `ui_tex_get` 加载这两张官方资产按坐标绘制，指针绕轮心缓出旋转 5 圈并按
  `<=7/>95→-5`、`<=0x24→-10`、`<=0x4d→-15`、其余 `→-20` 落点（与 90_ROULETTE 扣减分支一致）。


## EXTRA MEMORY / HSCENE 场景回想补齐 (v3.18)

用官方 exe（`EXTRA -> MEMORY`、空进度与 MEMORY COMPLETE 100% 两态截图）对照修正：

- `G40/0046` type `0x14`（20）是 HSCENE 场景回想格（`G40/003c` 页面 `hsmodeXX / hsmodeXX_on`）。
  - 解锁判定：官方点击对象 `0x900110` 用 `0x42e0a0` 查 `[HSC]` 已读表（86 条）；`G50/0004`
    标记与 `G50/0003` 全开/全关沿用现有 `seen` 表。
  - 绘制：锁定格覆盖 `asset[0]`（`nodata`，与官方空进度截图一致）；解锁格保留底图灰白缩略图，
    悬停时从 `asset[3]`（`hsmodeXX_on`）裁切彩色高亮；`hsmodeXX` 页面不再绘制右上角 CG 完成率
    （官方 0x4400b0 只在 CG 页显示；之前错误显示 `0`/`100`）。
  - 点击：已解锁把脚本名排入 `g_gal_scene`，`vm_gallery_take_scene()` 关闭画廊模态，主循环
    `vm_call_script(name)` 压入 view 当前帧后重播该场景脚本（对应官方 `0x41eeb9 -> 0x425aa0 ->
    0x425ac0`）；锁定格吞掉点击。场景 `RET` 后回到 view 的 `HSCMODEXX` 循环重建列表。
- 自动已读：对齐官方 `0x425ac0` 成功加载脚本后调用 `0x42e000`，在 `load_script()` 中调用
  `seen_mark_hsc(name)`，凡是 `[HSC]` 表内脚本启动即标记已读（主篇/EXTRA 都生效）。
- 验证：空进度进 `MEMORY` 11 格全部 `NO DATA` 与官方截图一致；100% 后为灰白缩略图、无右上数字，
  NEXT 翻到第 2 页正常；点击第 1 页 `N1_0031_001`、第 2 页 `N1_0032_014` 均进入场景并显示
  背景/立绘/旁白；`PREVIOUS/RETURN/NEXT` 悬停高亮与跳转正常。

## SYSTEM 菜单落实 / 地图选择存档 / title 前隐藏菜单 (v3.19)

- SYSTEM 五页交互修正：
  - 选中态绘制：每个选项按当前设置高亮（浅灰底黑字），不再只有悬停反馈；SW_GROUP 支持网格多行（S_MES_CONFIRM、S_SOUND/SOUND_HSE/SOUND_HSE03 各 4x2），SW_SLIDE 支持多行滑块（窗口不透明度/RGB、4 路音量、3 路效果音量），新增 SW_PUSH 第 5 页 8 个角色语音量滑块。
  - 修正右键四档映射（SYSTEM表示/ウィンドウ消去/スキップ/オート，1..4）；补全 S_END 退出、窗口默认重置、S_CLOTHES、S_TEST_GRAPHIC、S_SOUND_CHECK（重播最近语音）、S_FINISH_EFFECT、S_ECSTACY_NAVI、4 组 S_E_SPOT_*、页面标签高亮、S_TEXTSPEED/S_AUTOSPEED、S_ECSTACY_NAVI_COUNT、S_VP_SOUND_DOWN 等状态更新与持久化。
  - 实际行为接线：右键分配在对话/等待画面生效；滚轮按分配打开回溯；S_SKIP_S_STOP 控制选择支后是否取消跳过，S_SKIP_V_STOP/E_STOP 控制语音/射精文本取消跳过；窗口底图开关与不透明度作用到对白窗口；4 路音量与分类音效开关实时调整 BGM/语音/SE/HSE 增益；显示模式/分辨率沿用现有窗口切换。
  - 设置覆盖保存到 save/lune_system.cfg（存在则优先读取），避免覆盖官方 system.cfg。
- 地图选择界面存档：slot_ui_activate() 的 SAVE 资格加入 EV_MENU（地图选择/脚本菜单画面），实测在 90_MAP01_01 地图选择菜单打开 SAVE 面板点击槽 1 可覆盖已有 42,631 字节存档并正常写出，日志 [slotui] saved slot=1 idx=0。
- title 前弹出菜单：新增 g_before_title，从启动到首次进入 title 菜单（attention 免责声明、lune logo、brand/贩售信息）期间禁用顶栏 MAPMENU、底部工具栏、右侧栏及右键菜单；实测鼠标移到顶部/底部/右侧无任何弹出菜单，进入 title 后顶栏恢复正常。
- 尚未完全接入引擎影响的项：字体选择仍是预设循环（非官方字体对话框 UI）、全身裸体模式、射精位置/画面效果/绝顶导航在 H 场景脚本中的具体表现、文本逐字速度与语音等待策略；这些项目前已可点击、正确高亮并持久化。

## 2018 新作 CG 不渲染 / 回想已读持久化 (v3.20)

- 黑屏无 CG 定位：新作《ようこそスケベエルフの森へ》`06_18` 等脚本用 `G20/0000 fm_069_0001`
  加载分层事件 CG，该名称不在 pac 里，而是经 `_filemacro` 映射到 `069_00_00-00_1A`（Dgrd.pac）。
  `_filemacro` 在新作有 2579 条、`_charafilemacro` 有 1656 条，旧表上限 1700/1200 把
  `fm_069_0001`(第 1806 条)、`fm_102_0001`(第 2514 条) 等靠后的映射截断，`ui_file_layers`
  返回 0 后背景停在 `bl` 黑色。已将 `FCMAP_MAX/CMAP_MAX` 提到 4096，实测 `06_18` 正常显示
  デルヴァ/イヴリン事件 CG 与文本；同时修复 1200 条之后的角色立绘映射缺失。
- 已读表持久化：此前 `[HCG]`/`[HSC]` 已读标志只存在内存（仅内部快照附带），退出后 MEMORY 100%
  与自动标记的已读全部丢失。`seen_load()` 现在从 `save/lune_seen.dat`（或 `SIM_SAVE_DIR` 下
  `seen.dat`）恢复，`G50/0003` 全开/全关、`G50/0004`、自动标记 CG/场景已读变化时立即写盘
  （`SEN1` + 条目数 + 逐项 0/1）。实测点 100% 确认后重启，直接进シーン鑑賞仍是解锁缩略图，
  不再回到 NO DATA。

## 侵食度/UseItem 条件返回修正、截图色彩 (v3.21)

- G10/0005 语义纠正：地图脚本点击 status/UseItem 时先 `$glo[255]=1`，再 `CALL miniscenario3/2`；
  子脚本开头用 `G10/0005 ($glo[255]==1)` 守卫，条件成立应继续执行到 `G10/0008`
  （arg3=995 侵蚀度模态 / arg2=996 UseItem），不成立才返回。旧实现把成立当 RET，导致
  侵蚀度一打开就立刻退回地图（闪一下就消失），UseItem 守卫分支同样受影响。现改为
  条件成立继续、不成立 `stack_pop`。实测 90_MAP06 点侵食度后 EV_STATUS 保持显示
  （Sishokudo 剪影叠层），右键关闭后回到原地图菜单，不退出、不闪退。
- SIM_SHOT 改存 24 位 RGB BMP：32 位回读 BMP 在预览器里通道解读异常（看起来发红/反色），
  实际像素正常；改后截图色彩与官方画面一致。

## SYSTEM 残留项接入引擎 + 2018 底栏 SYSTEM 修复 (v3.22)

- 底栏 SYSTEM 无反应：`TWB_SYSTEM2`（2018 底栏右端 SYSTEM 键）动作名是 `SYSTEM2`，底栏点击走
  `ui_action()` 只认 `SYSTEM`，所以被忽略。`ui_action` 接受 `SYSTEM`/`SYSTEM2` 后，实测从标题
  START 进剧情、悬停底栏点击该键，日志 `[ui] action=SYSTEM2` 并正常打开 SYSTEM 文本设定页。
- テキストスピード（1..10，遅い→速い）：对白改为逐字显示，间隔 `102 - speed*9` ms（1=93ms 最慢，
  10=12ms 最快）；显示中点击/空格先补全当前行，再点一次才翻页；自动/跳过均等待或强制补全。
- ボイス等待策略：`audio_voice_active()` 暴露语音通道状态。オート中のボイス再生= ウェイト 时自动翻页
  必须等当前语音播完；= スキップ 时立即推进并截断语音。クリックで音声を止める=ON 时手动翻页/跳过会
  `SND_VOICE_STOP`；语音等待不再依赖固定延时。
- 全裸モード：从 Bgrd.pac 提取 7 名女主角全部立绘变体验证：`C01a..C07a` 第二段 00 均为全裸
  （如 C01a 00=裸/01=内衣/02=制服/03=私服）。`chara_clothes_name()` 开启时把
  `fm_C0Xa_NN_...` 的服装段替换为 00，用于 G50/00cb 与 G20/006e 立绘，改名缺档自动回退原名。
  实测 N0_3001_010：OFF 为私服立绘，ON 为同一姿势全裸立绘。
- 射精設定（ESPOT I/F/P/E）：「選択肢表示」=0 保持原选择肢；1/2 时在 G10/0014 解析后按选项
  标签自动跳转（NOW/KEEP→挿入、KOUNAI/GANSHA→フェラ、MUNENI/GANSHA→パイズリ、
  SONOMAMA/HAZUSHITE→その他）。实测 02_15 在 ESPOT=1 时 `[choice] auto-select NOW` 且不弹选择肢。
- 絶頂ナビゲーション：`Ecs_Navi_005..001` 序列按设置映射显示 `count-(5-k)`（ON、count=4 时脚本
  005→显示 004；OFF 时清除不显示；count=1 时只到 1）；ECSTASY 状态写入 lune_system.cfg 持久化。
- 射精時の画面効果：OFF 时抑制白色 0x0191 射精闪光（持续非零的载荷；map 事件的零时长 0191 保留）
  与 `SEH_E_*` 射精音。

## 按钮响应式显示 (v3.23)

原版工具栏/侧栏/标题菜单会按当前上下文隐藏某些按钮，不只是「禁言禁用」而是根本不显示；
模拟器此前把所有配置按钮恒常绘制。现已按运行时状态过滤绘制与点击（`ui_action_visible`）：
- 工具栏 VOICE：仅在当前事件是带语音的对白（`EV_TEXT` 且 `ev.voice` 非空）时出现；旁白/无语音行隐藏。
- 回想播放（EXTRA シーン鑑賞点开缩略图重播脚本）：`vm_replay_active()` 跟踪暂停的 view 脚本栈帧，
  QSAVE/QLOAD 从底栏消失、SAVE/LOAD 从侧栏/顶栏消失；脚本 RET 回 view 或回到标题/画廊后恢复。
- 标题菜单 LOAD：存档目录为空（无 savedata.001-100/101-110/999）时标题项 LOAD 不绘制、不可点
  （`save_any_exists()`，400ms 缓存），有任一存档即恢复。
实测 2018 版：空存档点标题 LOAD 无反应、有 savedata.001 打开 LOAD 界面；回想播放 02_05 语音行
底栏显示 BACKLOG AUTO SKIP VOICE SYSTEM CLEAR（有 VOICE、无 QSAVE/QLOAD），顶栏仅
SYSTEM/TITLE/END（无 SAVE/LOAD）；正常剧情顶栏含 SAVE/LOAD，且 VOICE 仅语音行出现。

## TITLE/EXIT/窗口关闭确认对话框 (v3.24)

原版对退出/回标题使用预渲染系统对话框（Agrd.pac 的 `sys_message_base_01`「ゲームを終了します。」、
`sys_message_base_02`「タイトル画面に戻ります。」与 `sys_message_button` 三态 YES/NO 按钮表），
位置取自 `[MESSAGE]` 的 `MES_POS_X/Y`、`MES_B_POS_X/Y`、`MES_B_WIDTH/HEIGHT`、`MES_B_NEXT_X`。
现模拟器在这些入口都先弹官方确认框（`g_confirm_kind` 1=退出 / 2=回标题，模态拦截输入）：
- 顶栏/侧栏/系统菜单的 TITLE、EXIT 按钮；系统菜单 S_TITLE / S_END。
- 脚本 `G40/0000`（标题 END 项）——不再直接退出，改为打开退出确认。
- 窗口关闭请求（`SDL_EVENT_QUIT`，含 X 按钮）——改为退出确认，YES 才真正退出。
NO / 右键 / ESC 关闭对话框并停留在当前画面；YES 才执行 `g_want_title` / `g_want_exit`。
实测 2018 版：标题点 END 显示「ゲームを終了します。」，NO 回到标题、YES 立即退出；剧情顶栏点 TITLE
显示「タイトル画面に戻ります。」，YES 回到标题启动序列；窗口关闭事件同样弹退出确认且 YES 退出。

## 系统存档 savedata.000 双向读写 (v3.25)

官方 exe 关闭时把引擎常驻变量/进度对象整块落盘到 `save/savedata.000`（固定 2,063,470 字节 =
0x1f7c6e）。已通过 exe 写入器 0x4527f0 的 slot==0 分支确认其精确块布局：
- 0x000 / 0x100 / 0x200 / 0x9d0 起分别是 4 个完整变量 bank：`$sta[256]`、`$sys[256]`、
  `$hsc[2000]`、`$cgv[5000]`（后两者就是场景回想 / CG 鉴赏的已读表，索引与 [HSC]/[HCG] 配置一致；
  bank7 真实容量为 5000，模拟器变量表已从 2000 扩到 5000）；
- 0x1d58 起为 2000×1024 的已读文本位矩阵（行=场景组、bit=行号）；
- 0x1f5d58 起为 exe 的音频/系统状态块 B..K（0x624/0x54/0xcd0/0x1e/0xa0/0xa0/0x28/0x44/0xa00/4）。
模拟器现在在启动时读取 `savedata.000`，把 `$sta/$sys` 写入变量 bank、用 `$hsc/$cgv` 导入
`g_seen` 已读表并同步 `lune_seen.dat`；退出时（含确认框 YES/窗口关闭）把四个 bank 写回原块
并保留位矩阵与音频/系统块。没有旧文件时按内嵌默认模板（基线 `$sta/$sys` 与 B..K 默认值）
生成同尺寸同布局的新存档。
实测：官方 `savedata.000` 放入空目录启动再退出，输出与原文件逐字节一致（diff 0）；
导入官方 100% 档得到 CG 1431/1431、HSC 86/86，导入 `.orig` 旧档得到 CG 0、HSC 21；
无档新建生成 2,063,470 字节文件，二次读入再写出仍逐字节一致。

## EXTRA キャラクタービューア实现 (v3.26)

此前 EXTRA 菜单的 CHARACTER VIEWER 项点击无反应，原因有两处：
- 视图脚本 CHARA01 标签用 `G40/003e` 打开角色鉴赏，但 engine 把 0x3e 当成
  “关闭画廊”直接返回；已改回官方语义（exe 0x443810）：打开角色鉴赏模态界面，
  清除画廊状态并进入独立 viewer（`vm_charaview_active`）。
- 模拟器完全没有解析游戏自带的 `_charaview` 宏，也没有绘制/交互层。

现已按官方 `_charaview` 宏与 `Agrd.pac` 的 `sys_charaview_button`（3 状态
×11 列按钮表）实现完整角色鉴赏：
- 解析 `_charaview` 的 `[CHARAVIEW]`、`[BG]`、`[CHARA01..N]`：背景列表、角色列表、
  衣装/表情名称与文件 token、CharaPose 姿势分页、`CharaStat/BGStat/CharaCostume/
  CharaExpression/CharaPose` 行规格、`B_MoveX/B_MoveY/B_Scale/B_Init/B_Hide/B_End`
  按钮坐标与图集切片、FontSize。
- 角色立绘按 `CharaName + CharaCostumeList + CharaExpressionList` 拼出官方
  `fm_...` 名字，经 `_charafilemacro` 解析为底层+表情两层贴图绘制；兼容宏里
  `_08._11` 的点号分隔笔误，以及部分角色衣装表条目数大于声明数量时的截断
  （实测两作全部 357 / 750 组角色立绘组合均可解析）。
- 右侧面板：5 行选择器（キャラ/背景/表情/衣装/ポーズ，ポーズ仅对有多姿势角色
  显示，如冥刻学园 CHARA05 的 2 姿势×8 表情）；每行有框体+左右小箭头，点击
  数值框弹出可滚动完整列表（滚轮/方向键/回车/点击），点击小箭头或悬停滚轮
  逐项切换；背景/角色/衣装/表情/姿势切换即时刷新立绘。
- 控制按钮：移动 X（左右）、移动 Y（上下，可叠放到 352/438）、扩大/缩小、
  デフォルト（重置居中适配）、隠す（隐藏全部 UI 只留画面，点击/ESC 恢复）、
  戻る（关闭 viewer 回到 EXTRA 菜单）；另外支持拖拽角色、方向键移动、右键/ESC
  返回。窗口关闭请求仍先弹退出确认，确认框层级优先于 viewer。
- 美术与布局：背景 1280×720 铺满，角色按画布高度适配左侧 0..1008 区域居中；
  右侧面板复用官方按钮图集（含内嵌文字）和 `FontSize=13/16` 字体。

实测：2018 版从标题 EXTRA 进入 CHARACTER VIEWER，默认为ルーシェ+空_昼+着衣表情；
切换角色/衣装(7种)/表情(12种)/背景(73种)、缩放移动重置隐藏返回均正常，关闭后
回到 EXTRA 菜单；冥刻学园 7 名角色/200 背景，CHARA05 出现ポーズ选择且切换姿势
生效，存档隔离目录测试无越界。

## EXTRA ミュージックギャラリー实现 (v3.27)

此前 EXTRA 菜单的 MUSIC GALLERY 点击后没有音乐鉴赏页：一是脚本 MUSMODE01 分支
没有像 CG/HSCENE 那样在末尾带 G10 循环，G40/0046 type2 终止项执行后脚本会直接
落进下一个 FLOW01 分支并覆盖成剧情流程图；二是 gallery 绘制/点击只处理
type10/20/1，音乐 cell 的 type30(曲目) 与 type31(STOP) 完全没接入，而且完成率
数字也会误画到非 CG 页面上。

现已实现：
- 引擎 `G40/0046` 记录 type30/31 cell（x1,y1-x2,y2 + BGM 名 / STOP），并在
  MUSMODE 页（asset[2]=musmode）遇到 type2 MENU 终止项时挂起脚本（`g_gal_wait_mus`），
  每 16ms 返回 EV_WAIT 直到点击 RETURN(MENU) 导航；导航后跳转 `MENU` 标签回到
  EXTRA 菜单。不再落入 FLOW01 分支。
- 渲染：底图用 `musmode` 全屏，hover 或当前正在播放的曲目 cell 叠画 `musmode_on`
  对应矩形（白色高亮条）；STOP/ RETURN 等按钮 hover 也叠画高亮；完成率数字只对
  `cgmodeXX` 页面绘制，音乐/回想/流程图页面不再出现多余百分比。
- 点击：type30 cell 调用 `SND_BGM_STOP + SND_BGM_PLAY(name)` 播放 `mus.pac` 中同名
  曲目（同名重播会从头开始）；type31 STOP 调用 `SND_BGM_STOP` 停止 BGM；RETURN
  返回 EXTRA 菜单后按脚本重新播放菜单 BGM02。

实测：2018 版 MUSIC GALLERY 显示 22 首曲目 + STOP + RETURN，hover 高亮对应白条，
点选 BGM03 日志 `[music] play BGM03` / `[audio] BGM BGM03` 生效，移开鼠标后该行
保持播放高亮；点 STOP 后 `[audio]` 停止且无高亮；点 RETURN 回到 EXTRA 菜单。
冥刻学园版显示 21 首曲目，hover / 播放 BGM01 / STOP 正常，页面对齐官方
`musmode`/`musmode_on` 素材。

## 文本框 RGB 合成接入与持久化 (v3.28)

SYSTEM 设定「ウィンドウ」页 4 行滑块里，第 1 行不透明度已通过
`SDL_SetTextureAlphaMod` 作用于 `sys_window_base01/02`，但 R/G/B 三行此前只写进
`g_set_win_rgb` 供滑块显示，绘制路径完全没使用，也不写进 `lune_system.cfg`。

现已实现：
- `draw_dialogue_ui()` 绘制消息窗口底图时，在不透明度同一处增加
  `SDL_SetTextureColorMod(wt->tex, g_set_win_rgb[0], g_set_win_rgb[1], g_set_win_rgb[2])`
  （越界钳制到 0..255），绘制后恢复 255,255,255 与 alpha 255，避免污染缓存纹理。
  默认 255,255,255 与旧行为完全一致。
- `g_set_win_rgb` 声明提前到 `draw_dialogue_ui` 之前；`settings_save()/settings_load()`
  新增 `WINDOW_RGB=r,g,b`（`parse_int_list(..., 3, 255)`），重启后保留用户调色。
- 验证：`N0_0030_013`（真矢对白）下 `WINDOW_RGB=255,255,255` 与 `255,96,48` 截取
  底部窗带同一点实际 RGB 为 (26,25,29) vs (26,9,5)，R 保持、G/B 分别按
  96/255≈0.376、48/255≈0.188 缩放，与乘法合成预期逐通道一致；运行后
  `lune_system.cfg` 正确写回 `WINDOW_RGB=255,96,48`。

## 已读文字变色接入 (v3.29)

此前 `S_READ_TEXT_COLOR`（SYSTEM 第 2 页）只持久化开关，`[MESSAGEWINDOW]`
`TEXT_READ_COLOR=ffff00` 从未使用，已读文本位矩阵也只是随 savedata.000 原样保留。
逆向官方 exe 后补齐：

- 官方结构：savedata.000 `0x1d58` 起 2000 行 × 1024 字节位矩阵；行 =
  `G50/0014` 事件/场景组 ID，bit = 当前脚本指令下标（最大支持 8192）。
  0x42dec0 查位、0x42df00 置位；文本执行前先保存旧值，已置位时
  0x4260a0 按 `S_READ_TEXT_COLOR && TEXT_READ_COLOR` 选字色，否则用
  `TEXT_COLOR`（白色）。
- `engine.c` 新增 `g_readtext` 矩阵与 `g_read_row`：每条指令取指时若为
  `G50/0014` 先更新行号，再查/置当前 token 位并记 `token_was_read`；
  `Event.read` 传给前端。调用栈帧同时保存/恢复行号（嵌套 CALL/RET，
  无 G50/0014 的子脚本沿用调用方行号），与官方位分布一致。
- `main.c` 的 `sysdata_load/save` 读写 `savedata.000+0x1d58` 的矩阵通过
  `vm_readtext_load_system/store_system`；`draw_dialogue_text` 在
  `ev->read && g_set_read_color` 时读取 `TEXT_READ_COLOR`（默认 ffff00）
  用于角色名与正文，关闭开关则保持白色。
- 验证：`N0_0030_013` 空档首次运行「真矢／はいっ」为白色（黄色像素 71 基线），
  退出写 savedata.000（2,063,470 字节）后同目录再运行同句变为黄色（黄色像素
  359）；`READ_TEXT_COLOR=0` 再次运行恢复白色（71）。矩阵行 7 = {0..5,20..27}
  对应 90_MAP00 从 `off` 标签 20 开始执行、Time00 切回行 0、返回后恢复行 7。

## 已读文字变色全脚本复查 (v3.30)

静态扫描两作全部脚本：
- 旧作 361 条、2018 作 169 条；所有含 G00 文本的脚本都在 token 0 有且仅有一条
  `G50/0014`，取值 0..1999；最大 token 数 4327（TakeItem00）/1559（_filemacro），
  均小于位矩阵每行 8192 bit 容量。仅 UseItem01 / view_* 等无文本脚本没有 G50/0014。
- 发现并修复：G00 文本后紧跟 `G10/0014` 选项时，文本会从 EV_TEXT 转成 EV_CHOICE
  的承接提示；之前仅复制 speaker/text，`ev->read` 丢失，已读台词在出现选项的瞬间
  从黄色变回白色。新增 `g_carry_read` 随 `g_text_carry` 一起设置/清除，EV_CHOICE
  复制给 `ev->read`。另 `vm_set_entry` 重置 `g_read_row=0`。

实测（每脚本空目录跑两次，统计底部黄色像素增量）：
- 旧作各 G00 文本 opcode：`N0_0030_012`(NARR, op0) 532→1882、`N0_0030_011`(op2)
  70→1016、`N0_0040_015`(op3) 86→857、`N2_0024_013`(op4) 0→947、
  `N0_3003_010`(op5) 0→384，全部第二次变黄；
- 回想/剧情脚本：`N0_1001_020` 0→887、`N0_3001_010` 0→2431、`N1_0031_011` 0→1583；
- 2018 作（用旧作 UI 资源兼容跑文本）：`00_04`(op3) 26→1579、`00_02`(op6) 0→411、
  `00_01`(op0 旁白) 0→880；矩阵行分别为 4 / 2 且位模式正确。

## SYSTEM 模态菜单收敛与缺失项审计 (v3.31)

- SYSTEM 显示时禁止顶/底/侧边弹出菜单：
  - 新增 `system_menu_open(page)`，所有入口（标题顶栏 SYSTEM、侧栏 SYSTEM、底栏
    SYSTEM/SYSTEM2、右键、S 键、SIM_SYS）统一调用：立即 `side_menu_close_immediate()`，
    并把底栏 `g_bottom_hover/g_bottom_anim/g_bottom_off` 与 `g_top_in_strip` 复位。
  - `draw_bottom_toolbar` / `draw_persistent_toolbar` / `draw_top_hover_menu` /
    `draw_map_menu_bar` / `draw_side_menu` 增加 `g_sys_open` 显式 return 守卫，
    即使上层调用来自 `draw_dialogue_ui` 或不经过 ui_groups_update 也不会画出。
- 实测（真实标题→START→剧情流程，逻辑 1280x720 输入）：
  - 打开 SYSTEM 后鼠标依次移到顶部(640,10)、底部(640,690)、右侧(1250,360)：
    截图仅 SYSTEM 文本设定页，无顶栏 MAPMENU、底栏、右侧 SAVE/LOAD/SYSTEM 栏；
  - 对照组不打开 SYSTEM 同样移动到右侧：右侧边栏正常出现，顶部/底部悬停正常，
    证明守卫只拦 SYSTEM 模态期间。
  - 流程：15 次点击过 attention/lune/brand 到标题 → START → 剧情对白；`S` 打开 SYSTEM。

同时审计了 SYSTEM 五页所有 `S_*` 部件，仍未真正接引擎的项：
- `S_FONT_SELECT`：只在 3 个预设间循环 + toast，`TTF_OpenFont` 字体从未重建。
- `S_VULGAR_WORD` / `[MESSAGEWINDOW] VULGAR_WORD_COLOR`：只存开关与颜色，
  未按 `[VULGARWORD]`（2018 作有词表，旧作无）给粗俗词染红。
- `S_GRAPHIC`、`S_TEST_GRAPHIC`（映射为 `g_set_startup_dialog`）：只存值，无消费点。
- `S_MES_CONFIRM` 4 个 ON/OFF：已存 `g_set_mes_confirm[4]`，但 EXIT/TITLE/关闭窗口
  的确认框未按开关跳过。
- `S_SOUND_HSE` / `S_SOUND_HSE03` 各 4 个 ON/OFF、`S_VP_SOUND_DOWN` /
  `S_VP_SOUND_DOWN_VOLUME`、`S_CHARA_VOLUME` 8 路：只存值/画滑块，未传入
  `audio_set_user_volume` 或角色语音播放增益。
- `S_SOUND_CHECK` 仅在已播过语音时重播 `g_last_voice`，否则 toast。
上述项保持已显示/可点击/持久化，待后续逐项按官方语义接入。

## 字体真实重载与 VULGAR_WORD 染红 (v3.32)

- 字体选择 `S_FONT_SELECT`：之前只在 3 个名字间循环并 toast。现在
  `load_fonts()` 先 `text_cache_shutdown()` + `wrap_shutdown()`（旧纹理缓存 key 含旧
  TTF_Font* 地址、换行缓存按旧字形宽度缓存），再关闭全部旧字体指针（去重，处理
  fallback 别名），按 `g_set_font_idx` 重开：0=Noto Sans CJK（23.92px）、
  1=Noto Serif CJK（23.92px）、2=Noto Sans CJK 大字号（29.90px，1.15x）；
  小号/选项/回想/存档/对话框字体一并重开。`settings_load()` 先载入 FONT，
  启动 `load_fonts()` 直接采用上次预设；`S_FONT_SELECT` 调用 `reload_fonts()`，
  失败回退旧预设。日志 `[font] preset=N path=... size=...`。
  实测：SIM_SYS=2 点击字体按钮 0→1 日志 NotoSerif、`FONT=1` 写盘，重启直接
  preset=1 且对白正常；再点 1→2 日志 NotoSans 29.90，`FONT=2`，对白换大字号渲染无崩溃。
- `S_VULGAR_WORD` + `VULGAR_WORD_COLOR`：解析 `[VULGARWORD]` 表（2018 作 34 词；
  旧作 0 词）。注意 cfg 行是原始 CP932 字节而引擎对白是 UTF-8，词表先经
  `vm_cp932_to_utf8` 转换再匹配。`draw_wrapped_ex()` 按行查找匹配词并分段绘制，
  未命中的行仍走整行原路径保证字距不变；命中词用 `VULGAR_WORD_COLOR`(ff0000)
  覆盖普通/已读黄色。开关 ON 时实时生效。
  实测 2018 脚本 `00_13_02` 第 7 token「……これがチンポ……、男のチンポぉ……！」：
  VULGAR=0 红像素 0/白 955；VULGAR=1 红 286/白 791，画面仅两处「チンポ」变红；
  同目录二次运行叠加已读黄色：红 286/黄 737 正常共存。

## MES_CONFIRM 纠错接入 + 音频 HSE/角色音量/语音效果音/声音测试 (v3.33)

- 纠正 v3.31 审计误读：第 1 页「確認メッセージの表示」4 项标签实际为
  Save / Load / QuickSave / QuickLoad（不是 EXIT/TITLE）。已按官方语义接入
  `g_set_mes_confirm[0..3]`：
  - Save（[0]）：在存档界面点击已有数据的槽位时先弹 `sys_message_base_03`
    「セーブデータを上書きします。」YES/NO，YES 后执行覆盖并 `slots_reload()`；
    空槽或关闭开关则直接保存。
  - Load（[1]）：读档界面点击可用槽位先弹 `sys_message_base_04`「ロードします。」
    YES/NO，YES 后 `load_slot` 成功再关槽界面；关闭则直接读。
  - QuickSave（[2]）：快速存档成功后按开关显示 `sys_message_base_06`
    「クイックセーブしました。」1.2s 通知（居中 y=MES_POS_Y+60），关闭不显示。
  - QuickLoad（[3]）：快速读档存在数据时按开关弹 base_04 确认，YES 执行快速读档
    并关闭槽界面；关闭开关直接读。
  - `confirm_yes` 将保存待执行槽位/动作，主循环事件处理后在局部状态上真正执行；
    测试 kind 3/4/5 显示对应底图与 YES/NO。
- 实测日志：QS 通知开/关截图有/无「クイックセーブしました。」；QLOAD 开 → `[confirm] open kind=5`
  → YES → `load slot=999` + `[load] confirmed slot=999 kind=quick`，关 → 直接 `[save] load slot=999`；
  槽位 Load 开 → `kind=4` YES → `load slot=1` confirmed；槽位 Save 覆盖 → `kind=3`
  YES → `savedata.001` 写入 `[slotui] saved slot=1 (confirmed)`。

- 音频设置真实接线：
  - H音SE 分类：`SEH_E/F/K/I` 对应 S_SOUND_HSE 第 1..4 行（射精/キス・フェラ/愛撫/挿入），
    `SEH_P/V/T/其他` 对应 S_SOUND_HSE03 第 1..4 行（打ち付け/吐息・鳴き声/器具/その他）。
    关闭分类在 `se_play` 直接抑制；HSE 通道改用 `g_vol_mul[3]`（H音SE 音量/开关），
    普通 SE 用 `g_vol_mul[2]`，G30/64 背景语音（c01a_name 等）用 `g_vol_mul[1]`。
  - 角色音量：`C01..C08` 对应第 5 页 MAYA/KIRIKA/AOI/RIO/REINA/NIJYOU/ERI/MOB 8 行；
    播放 VOICE（及同前缀背景语音）时按 `CHARA_VOLUME[idx]/100` 乘入该通道。
  - 语音播放时效果音压低：`S_VP_SOUND_DOWN` 3 行（通常効果音/H系効果音/バックグラウンドボイス）
    在 `g_voice.active` 时分别乘入普通 SE/HSE/BGV 通道；0=デフォルト（默认 50%），
    1=カスタム使用 `VP_VOLUME` 百分比。`audio_apply_user_volumes()` 统一把
    S_SOUND/HSE/HSE03/VOICE_CUT/VP/CHARA_VOLUME 推给音频层，设置改动实时生效。
  - S_SOUND_CHECK：无最近语音时不再只 toast，改为播放 vic.pac 内置样本
    `C01a_name`（G30/64 通用音）；有最近语音时仍重播 `g_last_voice`。
- 实测：脚本 `N0_0130_012` 播 `SEH_I_001`/`SEH_V_08_X01_A`：
  `HSE_ON=1,1,1,0` → `HSE suppressed cat=3 SEH_I_001`；
  `HSE03_ON=1,0,1,1` → `HSE suppressed cat=5 SEH_V_08_X01_A`。
  纯 HSE PCM：HSE 音量 80 → RMS 884.7，0 → RMS 0。
  `N0_0030_013` 仅语音：CHARA_VOLUME 100 → RMS 3954.9/peak 21306，0 → 0/0。
  `N0_1001_020` 语音+HSE：VP 行1 custom 0/100 → RMS 0 / 1401.4，デフォルト(50%) → 700.5。
  无语音历史点击 S_SOUND_CHECK → `[audio] SE C01a_name frames=154122`。

## 读档方块擦除转场 (v3.34)

之前漏掉的原因：这不是脚本 opcode，也不在 srp.pac 的 `[SYSTEM]`/`[LOAD]` 配置里，
而是官方 exe 读档恢复路径里硬编码的画面过渡，所以 opcode 统计/配置审计都探测不到。
从 OBS 录像逐帧测量官方行为并复刻：

- 网格 32×18，每块 40×40（逻辑 1280×720；录制 1080p 即 60×60 物理像素）。
- 第 (c,r) 块在 `(c+r)×100ms` 开始出现；块内用新画面从左上角起以正方形
  线性揭开，0→40px 用时 1000ms（旧画面保留在未揭开的右侧/下方）。
- 整屏左上→右下对角推进，总时长 `(31+17)×100 + 1000 = 5800ms`。
- 旧画面：打开 LOAD 界面时在模态 UI 绘制前抓取干净帧（`g_want_old_snap`
  下一帧 readback）；QLOAD 直接在读档前抓取上一帧。成功读档（槽位读档 /
  确认后读档 / QLOAD）在 `load_slot()` 内调用 `load_transition_begin()`。
- 合成：`load_transition_build()` 把旧截图整屏画到 `g_load_trans_comp`，
  再按块把当前新帧 `g_frame_tex` 的已揭开正方形区域(源/目标同坐标)贴回；
  最终 present 用合成纹理。转场期间屏蔽输入、暂停自动/等待推进；读档成功
  立即关闭存档槽界面（不走 500ms 淡出）。
- 实测：`SIM_SL_OPEN=1` 打开 `savedata.001`(map) 从 `N0_0030_013` 白色 CG 读档，
  0.6s 仅左上角出现小方块，1.5s 左上三角新图/右下旧图，3.5s 仅右下残留，
  5.5s 仅右下角少量残留，6.0s 完全变为新地图无残留；QLOAD 路径日志同样
  `[loadtrans] start dur=5800ms`。日志：`[loadtrans] captured pre-load frame 1280x720` /
  `[loadtrans] start dur=5800ms`。

## 修复标题界面读档后标题残留遮挡 (v3.35)

从标题画面 LOAD `savedata.001`（地图存档）时，读档脚本/音效/背景均已恢复
（`[off] restore ... bg=BG0100_g`、BGM06 播放、`[blend] BG0100_g set=1`），
但 `g_menu_base/g_menu_button/g_menu_bg` 仍是标题界面留下的 `title2/title3_on`；
`vm_official_restore()` 只调 `vm_menu_clear()` 清空 items，未重置菜单外观，
随后 `draw_script_menu()` 仍把 `title2` 全屏底图 + 标题按钮画在地图之上
（标题的旧菜单命中表 `g_ti_n` 也未清），因此看起来“只有声音切过去了”。

修复：`vm_official_restore()` 在 `vm_menu_clear()` 后重置
`g_menu_base="2_Select_base"`、`g_menu_button="2_Select_button"`、
`g_menu_bg[0]=0`、`g_ti_n=0`。实测同一套真实点击时序（标题→LOAD→槽1，
读取 `savedata.001`）：1.9s 方块转场左上角已露出地图，4.9s 仅右下角残留，
7.9s 完整地图 HUD，标题无残留。

## 阅档方块转场改为默认关闭 (v3.36)

复核反馈：原版并非每次读档都触发该方块转场（不同作品/状态条件未确定，2016
`ようこそスケベエルフの森へ.exe` 等未必有相同表现）。因此 v3.34 的实现改为
**默认关闭**：
- `load_trans_wanted()` 仅在显式设置 `SIM_LOADTRANS=1` 时返回真；关闭时不抓旧帧、
  不建转场纹理、不进入 `g_load_trans_active`、不屏蔽输入，读档后直接进入恢复场景。
- 槽位/确认/QLOAD 的快照捕获与恢复入口同样受该开关控制；默认零额外开销。
- v3.35 的菜单残留重置保持启用：标题界面读档后不再出现 `title2` 覆盖，实测默认
  配置下读取 `N1_0034_011` 存档后 1.9s 直接显示新 CG/对白窗口，无旧标题残影。
- 待有完整两作官方读档对照素材后再确认触发条件，决定是否按作品/条件恢复默认。

## EXTRA 界面禁用顶/底/侧边弹出菜单 (v3.37)

EXTRA 属于全屏自定义 UI：EXTRA 菜单（脚本 `view` 的 EV_MENU）、CG/HSCENE/MUSIC
画廊和角色鉴赏器都不应弹出顶部悬停菜单、底部工具栏或右侧边栏（含右键/S 键菜单）。

- 新增 `extra_ui_active()`：`vm_gallery_active()` / `vm_charaview_active()`，以及
  非回想播放状态下的当前脚本 `view`。回想播放（`vm_replay_active()`）保持原有
  剧情工具栏（仍按 v3.23 隐藏 QSAVE/QLOAD/SAVE/LOAD）。
- 绘制层：`draw_bottom_toolbar` / `draw_persistent_toolbar` / `draw_top_hover_menu` /
  `draw_map_menu_bar` / `draw_side_menu` 入口统一拦截 `extra_ui_active()`。
- 输入层：`ext_twb_allowed()`、`ui_groups_update(ui_active)` 排除 EXTRA（侧栏立即
  关闭、底栏归位）；右键 SYSTEM、S 键、底部栏/HUD/侧栏点击、L 键与滚轮回溯、
  `draw_side_menu` 直接 guard 同样屏蔽。
- 实测（标题→EXTRA，鼠标依次移到顶 640,10 / 底 640,700 / 右 1250,360 截图）：
  EXTRA 菜单、CG GALLERY、MUSIC GALLERY、CHARACTER VIEWER 均只显示自身界面，
  无顶部横条/底部工具栏/右侧栏。

## 2018 新作 STORY FLOW（ストーリーフロー回想）实现 (v3.38)

- 入口：2018 版 EXTRA 菜单 `FLOW01`（`view` 脚本 token378 起），共 9 页
  `flowmode01..09`，每页 `G40/003c` 给出 `notpassed,notpassed,flowmodeXX,flowmodeXX_on`，
  `G40/0046` type `0x16`(22) 格为流程节点（x1,y1,x2,y2 + `"key,script"`）。
- 反汇编官方 2018 exe（0x440300 画廊格 switch → type22 分支 0x440765）：
  - 第一字段经 0x402750 按逗号切出后调用 `0x42e180` 查 `[HSC]` 已读表（对象
    +0x1f605c 名字表 / +0x4f8 标志）；未通过则走 0x440740 画 `notpassed` 图章，
    已通过则切第二字段注册 0x900110 场景重播对象。
  - 2018 `[HSC]` 恰为 143 个流程节点脚本名（`00_01..09_15`），不再只是旧作 86 条；
    原数据唯一不一致格 `"03_12,03_13"` 保持 key/target 分开处理；`00_04f` 是真实脚本名。
  - 另一份独立 `flowchart` 脚本用 `G10/002a` 建菜单（`[type u16][count u16]base,sheet,`），
    节点显隐条件读取 `$sta[11..153]`（主线 `90_01_opening`/`90_03_common`/`90_04_*`
    顺序写 1，`$sta[11+n]` = 第 n 个节点）；`vm_official_restore()` 现保留系统级
    `$sta`/`$sys` bank（槽存档不含这两个 bank，之前读档清零会丢流程进度）。
- 引擎/前端：
  - `G40/0046` type22 解析 `seen=seen_get_hsc(key)`；`G10/002a` 解析并重置菜单。
  - `draw_gallery` type22：未解锁格叠加 `asset[0]`(notpassed 120x68) 图章；已解锁格
    悬停从 `flowmodeXX_on` 裁切彩色高亮；点击未解锁被吞掉，已解锁把第二字段排入
    `g_gal_scene`，由现有 `vm_call_script()` 重播并 `vm_replay_active()` 保持回想态。
  - 脚本驱动解锁沿用既有机制：加载任何 `[HSC]` 脚本自动置位（`load_script`），
    `G50/0004 [on][name]` 置/清，`G50/0003` 全开/全关；持久化到 `seen.dat` 与
    savedata.000 `$hsc[2000]`。
- 实测（完整 2018 GameData，`SIM_NOWAIT` 进标题→EXTRA→FLOW）：
  - 空档 page1 24 格全部盖 `Not passed`；运行 `00_01` 后仅第 1 格解锁并持久化
    （删掉 seen.dat 仅留 savedata.000 恢复仍 seen=1），悬停显示彩色；
  - 点击第 2 格（未解锁）日志 `flow locked key=00_02` 并停留页面；点击第 1 格
    日志 `flow replay key=00_01 script=00_01` → `[call] host -> 00_01` 进入场景，
    黑屏后显示该节点旁白；所有 9 页 type22 构建正常（total=24/18/18/16/12/18/10/13/14）。

## 巨乳エルフ母娘催眠 脚本扫描与 2018 新操作码补齐 (v3.39)

- 扫描 `/mnt/E/PC/ルネ/巨乳エルフ母娘催眠/SRP.pac`（文件头 116 条，`namelen=17`，6 个 `_*` 宏/配置条目，110 个干净脚本、25,644 个 token、最大 545 token）：共 62 个唯一 opcode，**全部落在既有 opcode 集合内，无新 opcode**；其事件 ID `G50/0014` 范围 0..1999。它与 2018《ようこそ》共享 `G30/0196`、`G40/002c/003c/0046`、`G20/006e/01fe` 等 2018 指令，另用了 `G30/0196`（旧作 2016 未出现）。
- 重新全量扫描 2018 完整版《ようこそ》（163 个干净脚本、66 个唯一 opcode）发现相对早期 88 项列表漏计 3 个：
  - `G10/002a`：`flowchart` 脚本的流程模式菜单创建（v3.38 已实现 `parse_menu_create`）。
  - `G20/01f6`：`[slot u16]` 写入 `[this+0x79c81e]`（old 0x42ab52 / yk 0x42ac32）；`0x41a990` 清 10 个图层槽时跳过该槽，用于保护 `filter001` 等覆盖层不被 `G20/00c8/00cb` 清除（`05_03`/`05_08`，slot 9）。
  - `G20/01f7` 修正：并非 TIME 复位（TIME 由 `G20/01f5` 显示/隐藏），实际把 `0x79c81e` 写为 `0xffffffff` 解除受保护槽（old 0x42aba4 / yk 0x42ac84）。
  - `G30/00c9`：`[00 00][9999 u16] + SE 名@+4`，与 `G30/0196` 相同的 SE 播放变体（`00_01`/`05_08`/`08_10`）。
- `engine.c`：新增 `g_anim_protect`/`anim_clear_layers()`，G20 背景/`00c8`/`00cb` 清层改用受保护清空；`parse_gfx` 支持 `01f6` 并修正 `01f7`；`do_sound` 支持 `00c9`。
- 实测：`08_10` 运行到 token 5 `G30/00c9` → `[audio] SE SE_a11_0301`；`05_03` 运行到 token 132 `G20/01f6` → `LAYER_PROTECT slot=9` → `[anim] set slot=9 'filter001'` → token 135 `G20/01f7` → `LAYER_PROTECT cleared` → token 136 `00cb` 正常清层换立绘；旧作对白/背景回归正常。
- 全库并集更新为 **91** 个唯一 opcode（G00 10 / G10 18 / G20 19 / G30 16 / G40 12 / G50 16），根 README 全表与统计已同步。

## 按攻略通关《巨乳エルフ母娘催眠》并修复通关/解锁阻塞 (v3.40)

按 `https://seiya-saiga.com/game/lune/elfsaimin.html` 用 `SIM_SKIP`/`SIM_FAST_SKIP` 自动跳过正文、`SIM_CHOICES` 自动选择分支，实际从新游戏走到全部 6 个结局并保留三个攻略分支点存档。过程中发现并修复以下真实 bug：

- **17 字符脚本名被截断**：`PacEnt/Script.name[17]` 且装载仅复制 16 字节/`namelen<16`，导致 `90_03_01_family_a`、`90_03_02_knight_a`、…（7 个 17 字符脚本）`[warn] script not found`，地图选 FAMILY_A/KNIGHT_A 后无限空转。改为 `name[64]`、按 `namelen` 完整复制、`snprintf` 保存脚本名。
- **地图菜单在 G10/002b 与 G10/0034 之间插入条件/跳转**：`90_02_main` 的菜单块形式是 `002b` → `IF` → `0034(FAMILY_A)` → `JMP` → `LABEL` → `IF` → `0034(KNIGHT_A)` → `0034` → `RET`。原 VM 在 `002b` 后的第一条非 setup 指令就强制返回 `EV_MENU`（此时 items=0）而卡死。现在 `g_menu_pending` 期间会继续执行 `G10/0000/0001/0004/0005` 控制流直至真正的非菜单指令。
- **无可点击项的菜单阻塞**：当所有地图按钮因进度条件隐藏、只剩 kind5 图片部件时，原代码仍以 0 个可见项返回 `EV_MENU` 永久等待。现在 `k==0` 时结束菜单阶段并继续执行（地图全部完成后正常 `RET` 推进）。
- **`G20/0008` 特效层未计入 CG 已读**：`00_03[10]` 用 `G20/0008` 显示 `fm_003_0001`（`[HCG]` 第 49 项），原 `seen_mark_cg` 只在 G20/0000/0001/0002 背景切换调用，导致最后 1 张 CG 永远无法解锁。`parse_gfx` 的 `0x0008` 分支现在同样标记 `seen_mark_cg(g_fx_name)`。
- **保持更长官方 `savedata.000` 尾部**：本作官方系统档为 2,064,074 字节 = 通用 2,063,470 字节格式 + 604 字节零填充；`sysdata_load/save` 现在按读入长度回写，加载后退出不截断，实测官方档读入再写出逐字节一致。
- **测试钩子**：`SIM_SKIP=1`（启动即跳过）、`SIM_FAST_SKIP=1`（连续 EV_TEXT 在循环内推进不逐行渲染）、`SIM_CHOICES="a,b,..."`（按序自动选择）、`SIM_CHOICE_SAVE="ord=slot,..."`（选择前写入指定官方槽）、`SIM_LOAD_SLOT=N`（启动后直接走 `load_slot` 读取存档）、`SIM_QUIT_ON=staffroll`（到 staffroll 正常退出落盘）。

实测流程：
- 新游戏主线：`00_02` 选 1「向乳沟里射精」→ `00_07` 选 1「提出疑问」→ `01_00` 选 0「射在嘴里」→ `02_02` 选 0「再射一次」→ `07_08` 选 3「两个人还不够」（并存 slot1）→ `08_04` 选 1「要怀孕就乖乖请求我」（并存 slot2）→ `09_03` 选 1「让迪涅琳德屈服」（并存 slot3）→ `16_01..16_05` ハーレムEND。
- 从存档分支：slot1 分别选 0/2/1 → `11_01..04` アルミアEND / `13_01..05` アルミア＆エフィルディスEND / `12_01..04` エフィルディスEND；slot2 选 0 → `14_01..04` ナルルースEND；slot3 选 0 → `15_01..03` ディネリンドEND。
- 差分 CG 轮：`90_01_opening` 选 0「スキップしない」→ `00_02` 选 0「给埃菲露迪斯射满精液」→ `00_07` 选 0「默默地看着」→ `01_00`/`02_02` 选 1「射在脸上」→ 继续主线；解锁 `fm_002_0025..28`、`fm_021_0009/0026..28/0031`、`fm_023_0010..13`。
- 结果：`lune_seen.dat` 与 `savedata.000` 均为 CG **1632/1632**、HSC **80/80**；EXTRA CG GALLERY 显示达成率 **100%**（5 页缩略图全部可选），MEMORY 80 个回想全部可见，MUSIC GALLERY 18 曲正常。保留存档与截图位于 `saves/jv_saimin/`。
- 回归：旧作与 2018《ようこそ》标题菜单仍 `visible=5/6` 正常构建等待，无脚本缺失。

## savedata.000 全屏/分辨率字段与官方 exe 互通 (v3.41)

- 官方引擎把窗口显示设置存在系统存档状态区 `$sys` bank 开头（`savedata.000` 文件偏移
  `0x100..0x102`，对应引擎结构 `+0x5a6bae..0x5a6bb0`，官方渲染/切模式代码
  `0x41b240` / `0x4575a0`）：
  - `0x100` = 全屏标志（`0` 窗口 / `1` 全屏）；
  - `0x101` = 分辨率组（`0` = 4:3 normal 列表 / `1` = 16:9 wide 列表）；
  - `0x102` = 当前组内所选模式下标（`DEF_WINDOW_N_STAT%02d` / `DEF_WINDOW_W_STAT%02d`）。
- 之前模拟器只把 `SCREEN_FULL` / `SCREEN_GROUP` / `NS_MODE` / `WS_MODE` 写进自己的
  `lune_system.cfg`，`savedata.000[0x100..0x102]` 始终保持模板旧值，官方 exe 读我们的
  存档时看不到修改后的全屏/分辨率。
- `main.c` 新增 `sysdata_sync_display()` / `sysdata_apply_display()`：
  - `settings_save()` 与 `sysdata_save()` 都把当前显示设置同步进 `$sys[0..2]` 及
    `g_sysdata_raw[0x100..0x102]`，退出落盘后官方 exe 读取即得到相同的全屏/分辨率；
  - 启动时若 `savedata.000` 比 `lune_system.cfg` 更新（或没有 sidecar cfg），则反向读取
    `0x100..0x102` 并重新 `display_apply()`，官方 exe 修改过的显示设置也能回到模拟器。
- 实测（`SDL_AUDIODRIVER=dummy` + `SIM_SAVE_DIR` + `SIM_QUIT_ON=start`）：
  - 配置 `SCREEN_FULL=0, SCREEN_GROUP=0, NS_MODE=1` 退出后 `savedata.000` 字节
    `010102` → `000001`；
  - 反向把 `savedata.000` 设为 `00 01 00`（窗口/wide/idx0）且比 cfg 新，启动日志显示
    `[display] mode=window group=wide idx=0 res=960x540 fullscreen=0`。

## 开头 info/attention 界面点击加速 (v3.42)

- 原版在标题前信息页（`start` 的 `attention` 6 秒、`logo` 1 秒、`brand_call` 4 秒，以及
  `start_title` 的 1 秒标题入场）等待期间允许点击提前通过。
- 主循环此前 `EV_WAIT` 仅等待 `g_wait_until` 或 SKIP，点击无响应；现对 `g_before_title`
  期间左键点击/空格/回车设置 `want_advance` 立即结束当前等待（标题出现后不再生效，避免
  跳过游戏内正常定时等待/演出）。
- 实测（无 `SIM_NOWAIT`，`SIM_INPUT` 在 200/800/1300/1800ms 点击中心）：
  155ms `attention WAIT 6000` → 204ms 点击跳过 → `logo WAIT 1000` → 800ms 点击跳过 →
  `start WAIT 4000` → 1303ms 点击跳过 → `start_title WAIT 1000` → 1801ms 点击跳过 →
  1806ms `EV_MENU script=start nopts=5`，约 1.8 秒进入标题（原本约 12 秒）。

## 开头「名前の入力」对话框与玩家名替换 (v3.43)

- 重新逆向 `G00/0014`（exe `0x426547`）：此前误判为 MSG_FLAG/清消息元数据，实际是
  **名字输入阻塞指令**。payload[0]（nibble 解码后）为模式 0..4，分别打开 Win32 对话框
  资源 `0x67/0x68/0x85/0x86/0x84`（103/104/133/134/132，标题「名前の入力」）：
  - mode 0：1 字段「主人公の名前を設定してください。（全角5文字）」（巨乳）；
  - mode 1：氏 / 名（冥刻 `start` 的 `G00/0014 hex=01 00`）；
  - mode 2：氏 / 名 / 渾名；
  - mode 3：氏 / 名 / 渾名１ / 渾名２；
  - mode 4：氏 / 名 / 朝霞からの呼び名 / 月乃からの呼び名 / 夕希からの呼び名。
  - 按钮：`決定`（ID 1000，校验每个字段 1..5 个全角字符，否则报
    「名前が正しく設定されていません。全角５文字以内で設定してください。」）、
    `デフォルト`（ID 1001，恢复 `[GAMESYSTEM] PLAYER_NAME%02d` 默认值）。
- 玩家名存储：`savedata.000 +0x1f70be` 为 10×16 字节 active names，`+0x1f715e`
  为 10×16 字节 default names，`+0x1f71fe` 为 10×u32 是否与默认不同；文本替换函数
  exe `0x424e30` 把 `＄α/＄β/＄γ/＄δ/＄ε` 依次替换为 active name[0..4]。
- `engine.c`：新增 `vm_player_name/default_name/name_set/name_valid`、`EV_NAME`
  （`Event.name_mode`）与动态 `clean_text` 占位符替换；`G00/0014` 返回 `EV_NAME` 阻塞。
- `main.c`：实现原版布局风格的「名前の入力」模态窗（标题栏、提示、氏/名等标签、输入框、
  決定/デフォルト按钮、错误提示、光标）；`SDL_StartTextInput` 接收 UTF-8 输入，支持退格、
  Tab/上下切换、回车确认、Ctrl+V 粘贴；`SIM_NAME="氏,名"` 可自动填充用于自动化。
  `sysdata_load/save` 同步 savedata 两张姓名表与差异标志，确认后立即落盘。
- `SIM_INPUT` 新增 `text:...` 注入（SDL_EVENT_TEXT_INPUT），便于验证输入。
- 实测：
  - 开头点击 START 后弹出 mode=1 对话框并预填 active 名（浅田/真）；点击「デフォルト」→
    「決定」后写回浅田/真，flags[0..1]=0；
  - `SIM_INPUT` 注入 Backspace/`text:空`/Tab/`text:星`/Enter 后 active=`浅空/真星`，
    flags=1,1；`SIM_NAME="夜空,星"` 同样写入；
  - 使用该 savedata 运行 `N0_0010_010`：`＄α先生` → `夜空先生`、speaker `＄β` → `星`；
    非法半角 `A` 确认时停留弹窗并显示两行红色错误提示。

## 资源 patch 覆盖与汉化 exe 内嵌资源提取 (v3.44)

- `冥刻学園受胎偏_chs_gpt3.5.exe` 是在原版 exe 外套 Enigma Virtual Box，`.enigma1` 中
  内嵌了 `%DEFAULT FOLDER%\srp_2.pac`（2,738,039 字节，362 条目，含 337 个汉化脚本与
  汉化配置尾部，另增 `_vulgarword`/`[VULGARWORD]`）。原版代码本身未改：引擎允许多个
  脚本归档 `srp.pac`、`srp_2.pac` … `srp_10.pac`。
- 新增 `extract_evb.py`：解析 PE `.enigma1/.enigma2` 中的 EVB 文件记录，将内嵌资源按
  原文件名提取到 exe 同目录 `patch/`（本次已生成 `冥刻学園受胎偏/patch/srp_2.pac`）。
- 新增 `sdl3/patch.c/.h` 资源覆盖解析：
  - `patch_init(pac)` 取 pac 所在目录为游戏目录，`<game>/patch/<name>` 始终优先于
    `<game>/<name>`；无 patch 同名文件则使用原文件（支持大小写不敏感回退）。
  - `patch_resolve()` 用于脚本归档、图形 `Agrd/Bgrd/Cgrd/Dgrd/grd_2.pac` 与音频
    `mus/se/sse/vic/vic_2.pac`，因此 `patch/<同名.pac>` 可直接整体替换官方归档。
  - `patch_config_source()` 按 `srp_10..srp_2 -> srp.pac` 从高优先级归档中选择带
    `[GAMESYSTEM]` 配置尾部的包作为 `cfg_init()` 数据源。
- `engine.c`：`vm_init()` 不再只载单个 `srp.pac`，而是按 `srp.pac` + `srp_2..srp_10`
  顺序合并归档索引；同名脚本条目由高编号归档（含 patch 同名归档）覆盖低编号归档，
  缺失脚本仍可从基础包回退。`PacEnt` 改为存数据指针，新增 `vm_script_entry()` 供
  `grpimg.c` 的 `_filemacro`/`_charafilemacro` 读取合并后的条目；`vm_get_macro_text()`
  同步走合并索引。
- `main.c`：启动先 `patch_init(pac)`，用 `patch_config_source()` 路径调用 `cfg_init()`。
- 实测：
  - 有 `patch/srp_2.pac`：日志 `config source: .../patch/srp_2.pac`，
    `loaded script archive .../srp.pac (361 entries)` +
    `.../patch/srp_2.pac (362 entries)`；`N0_0010_010` 首句显示
    「当我醒来时，发现自己在一个陌生的地方。」，截图中文渲染正常；标题 `start` 流程正常。
  - 移走 `patch/srp_2.pac`（空 `patch/`）：仅加载 `srp.pac (361)`、配置源 `srp.pac`，
    同一脚本显示日文原句「目覚めた僕がいたのは、見慣れない場所だった。」，确认无 patch
    内容时不替换。

- 同脚本亦已用于《冥刻學園胎動編_chs_gpt3.5.exe》：提取到游戏目录 `patch/srp_5.pac`
  （1,889,366 字节，316 条目，配置尾部偏移 `0x1c3ccd`）；启动日志显示配置源
  `patch/srp_5.pac`，脚本归档按 `srp.pac(316)` + `patch/srp_5.pac(316)` 合并，
  `0001_N4_0080_010` 对白输出简体中文（如「到达学园后，我没有回答惠理老师的话，下车走了出来。」）。

## 胎動編前作继承读取与脚本目标空白修复 (v3.45)

- 官方机制（`冥刻學園胎動編.exe`）：`90_01_opening` 选择读取前作后执行 `G40/0019`
  （exe handler `0x43c260`，调用自 G40 分发表 `0x42c275`）：
  - 配置 `[INHERITLOAD] LOAD_REG_KEY=SOFTWARE\ルネ\冥刻学園受胎偏`，exe 用
    `RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &hkey)` + `RegQueryValueExA(hkey, "Dir")`
    取得前作安装目录，再拼 `%s\save\`（exe `0x43cfdf..0x43d0a8`），列出
    `%sinheritdata.%03d`；默认路径方案也支持 `%s\` 回退。
  - 前作通关时 `90_05_end` 的 `G40/0018` 写出 `inheritdata.NNN`（42,631 字节官方槽快照）。
  - 槽快照布局：`$glo[256]@0x190`、`$map[100]@0x290`，变量区止于 `0x2f4`；exe 预读
    `0x2f4` 前缀（`0x456180` handler 调用自 `0x4508c7`），选择后恢复这两个变量 bank；
    `90_01_opening[7]/[8]` 用 `$glo[7]>=1 || $glo[8]>=1` 判断继承是否生效。
- 模拟器实现（无 Windows 注册表）：
  - `engine.c` 新增 `EV_INHERIT_LOAD`、`G40/0019` 返回阻塞事件、`vm_inherit_load_resolve()`；
  - `main.c` 新增 `inherit_load_prev_dir()`：`SIM_PREV_SAVE_DIR` 显式指定（可给前作目录或
    其 `save/`）；否则由当前 `srp.pac` 目录的父目录 + `LOAD_REG_KEY` 末段尝试前作目录
    （并试 `学/學`、`偏/編` 变体及常见目录名）；再扫描同级目录中任意带
    `save/inheritdata.*` 的文件夹；最后回退当前 `save/`。
  - `G40/0019` 扫描 `inheritdata.NNN`（读取 `0x10` 摘要显示），弹出 5×2 选择界面；鼠标/
    方向键/Enter/ESC/右键操作。选择后复制文件 `0x190..0x28f` 到 `$glo`、`0x290..0x2f3`
    到 `$map`；取消/无文件返回 -1，脚本继续显示「开始游戏时不读取存档，可以吗？」。
  - 自动化钩子 `SIM_INHERIT_SLOT=1`（按槽号或索引自动选择），`SIM_SAVE_DIR` 与
    `SIM_PREV_SAVE_DIR` 可分离测试。另修正 `init_save_dir()` 在设置了 `SIM_SAVE_DIR` 时
    不填充 `g_pac_dir` 的问题。
- 同时修复 `G10/0001/0002/0004` 的脚本/标签目标未 trim 的问题：胎動編脚本含前导空格目标
  `" 90_03_root_black"`、`" 90_04root_white"`，此前日志出现
  `[warn] script not found:  90_03_root_black` 并在 `90_04root_white` 处空转/直接 END；
  现 `do_goto()` 与 IF_GOTO 统一 `trim_ws()`，两脚本均正常加载（实测输出「对了……确实，
  那个时候……」/「等等，请冷静！你们两个都冷静下来！」等对白）。
- 实测：
  - 临时前作目录 `/tmp/lune_prev_test/inheritdata.001`（复制自旧作 `savedata.101`，
    `$glo[7]=2,$glo[8]=1`）：
    - `SIM_INHERIT_SLOT=1`：日志 `[inherit] prev save dir=... files=1`、
      `loaded slot=001 glo7=2 glo8=1` → `90_01_opening[7] G10/0004 OP1` →
      `[11] G10/0000`，跳过「开始游戏时不读取存档」并进入故事梗概询问；
    - 界面实测：`SIM_SHOT_DELAY=500` 截图显示「前作の引き継ぎデータを選択」/`No.001`/
      摘要「リオと玲奈」/底部操作提示正常；`SIM_INPUT='click:200,265@800'` 点击槽位后
      恢复变量并继续 OP1。
  - 空前作目录：`[inherit] files=0` → `resolved slot=-1` → `90_01_opening[9]`
    「开始游戏时不读取存档，可以吗？」正常出现，不阻塞。
  - 旧作目录 `/mnt/E/PC/ルネ/冥刻学園受胎編/save` 当前只有 `savedata.*` 无 `inheritdata.*`；
    需先在前作结局触发「保存继承数据」（`G40/0018`）生成，或把继承档放入 `SIM_PREV_SAVE_DIR`。

## 胎動編 G20/000c 长 CG 压扁修复与新增 opcode 审计 (v3.46)

- **现象**：`0102_K0_0020_010` 中 `G20/0000 fm_107_0003` 之后画面被纵向压扁。
  原因是 `fm_107_0003` 的资源画布为 **1280×1380**（`107_00_00-00_1A` +
  `107_00_00-02_1A`，后者 `place_top=31`），而 `draw_bg_named()` 对 `fm_*` 图层
  用 `sx=WIN_W/cw, sy=WIN_H/ch` 分别缩放，把 1380 高整图压进 720 高；同时本作新增的
  `G20/000c` 未实现，之前那段真正用来做长 CG 上下卷动的指令全部是空操作。
- **G20/000c**（官方 handler `0x4292bb`）：
  - 载荷：`u16 mode(=1)`、`u8 variant`、`i16 x1,y1,x2,y2`、`u16 s1,s2,s3,s4`、
    `u16 dur`（偏移 3..20），资源名在 +21（`fm_*` 走 `_filemacro`，或 `BGxxxx_x`）。
  - 语义：重建图层集合（清除旧动画层），按
    `left = 640 + x - cw*sx/2`、`top = y + ch*(1-sy)/2`（`sx/sy` 为百分比 /100）
    定位；`dur>0` 时在起止位置与缩放间线性插值，`dur==0` 静态。
  - 典型数据：`fm_107_0001/0002` at `(0,-660)` 100%；`fm_107_0003`
    `(0,-660)->(0,-400)` 2000ms、`(0,-400)->(0,0)` 1000ms（长 CG 从底部卷到顶部）；
    `BG2900_d` `(100,150)->(-100,150)` 150% 3000ms（背景平移缩放）。
  - 实现：`engine.c` 保存 `g_cg_anim_*` 状态并暴露 `vm_cg_anim_get/serial`，BG 切换
    （`G20/0000/0001/0002`）时清除；`main.c` 在主背景之上绘制该图层，`ui_draw_scaled`
    越界裁切天然实现卷动；`G20/000c` 显示图像同时 `seen_mark_cg`。
- **背景缩放修复**：`draw_bg_named()` 对 `fm_*` 分层背景改为按画布宽度统一缩放
  （`sx=sy=WIN_W/cw`，1280 宽画布即 1:1）；非分层静态背景在 `cw/ch>0` 时同样按
  画布 1:1 放置并使用 `px/pt`。1280×720 资源与旧行为逐像素一致，1280×1380 长 CG
  不再被压扁；`G20/0000` 默认从画布左上角显示，与 `000c` 卷到 `y=0` 后的画面一致。
- **G20/006b**（官方 handler `0x42a06e`）：与 `000c` 同族的角色图层动画：
  `u16 mode, u8 kind, u16 pad, i16 x1,y1,x2,y2, u16 s1..s4, u16 dur`，
  `charafilemacro` 资源名在 +23（如 `fm_C01a_03_0_0_0_02`，图层画布 743×2048）。
  已按 `ui_chara_layers` 解析并走同一动画绘制路径（`0015_N4_0160_013[60]/[63]`）。
- **本作其余新 opcode（审计结果）**：
  - `G20/012c`：影片播放（官网 `0x458cc0`），载荷 `u8 + u16 + 文件名`；
    `movie01.mpg`（35s 片头）与 `movie02~04.mpg`（4.08s，共 34 处脚本引用），
    1280×720@60fps；当前未实现（无操作）。
  - `G20/0262`：10 槽时间轴/抖动系统（`0x2a8d6a+slot*0x30`，更新函数
    `0x45ab30` 每帧产出两个浮点偏移；`0x45ab20` 重置/`0x42b634` 全清），
    仅 `0314_K1_0222_040` 使用（payload `00 | 0000 | 1e00 | 0000 | 0000 | 2c01 | 0100`）；
    当前未实现。
  - `G40/0019` 继承读取已在 v3.45 实现。
- **实测**：
  - `0102_K0_0020_010`：`[gfx] CG_ANIM fm_107_0003 (0,-660)->(0,-400) ... dur=2000`，
    620ms 截图显示 1280×1380 CG 的**底部 720 行**（下腹/腿，比例正常）；
    `SIM_SHOT_DELAY=1180`（`G20/0000 fm_107_0003` 之后）显示**顶部 720 行**
    （脸/上胸，比例正常），不再压扁。
  - `0015_N4_0160_013[60]/[63]`：`[gfx] CG_ANIM(006b) fm_C01a_03_0_0_0_02 ... s=69`
    正常解析，无崩溃；`巨乳エルフ母娘催眠` 开场回归正常。

## 胎動編 G20/012c 影片播放与 G20/0262 图层抖动实现 (v3.47)

- **G20/012c 影片播放**（官方 `0x42b17f` → `0x458cc0`，引擎状态 `0xf200`）：
  - 载荷：`u8 flag`、`u16 arg`、文件名（偏移 +3），脚本分别为
    `movie01.mpg`（片头 34.8s）与 `movie02~04.mpg`（4.08s，共 34 处引用），
    位于 `<game>/movie/`，1280×720 MPEG-1 视频 + 48kHz MP3 音频（平均 30fps，
    MPEG-PS 起始 PTS 约 0.51s）。
  - 新增 `sdl3/movie.c/.h`（libavformat/libavcodec/libswscale/libswresample）：
    `movie_audio_prepare()` 第一遍解出全部音频并重采样为 44.1kHz 立体声 S16
    （`swresample`），再 `av_seek_frame(0)` 重置；`movie_video_next()` 逐帧解码
    经 `sws_scale` 转 RGBA，PTS 按首帧归一化（消除 0.5s 起始偏移）。
  - `engine.c`：`G20/012c` 解析为 `EV_MOVIE`（`Event.movie/flag/arg`），阻塞式
    返回；`audio.c` 增加 `audio_movie_push()/audio_movie_clear()` 直写 PCM 到
    SDL 音频流（播放期间不泵游戏混音）。
  - `main.c`：`movie_play_modal()` 以墙钟 + 视频 PTS 驱动全屏播放、音频按
    `播放时刻+150ms` 预推；ESC/回车/空格/点击/关窗可跳过；`SIM_MOVIE_SKIP=1`
    或 `SIM_SKIP` 直接跳过（自动化脚本不被 35s 片头拖住）。测试钩子
    `SIM_MOVIE_AT=ms` + `SIM_MOVIE_SHOT=out.bmp` 可在指定时刻抓帧并提前结束。
  - Makefile 链接 `libavformat libavcodec libswscale libswresample libavutil`。
  - 实测：
    - `0902_W0_0020_010`：`[gfx] MOVIE movie04.mpg` → `EV_MOVIE`；无跳过时
      `[movie] done movie04.mpg shown=121 skipped=0 elapsed=4.00s`，随后继续
      `WAIT 1000`/SE/对白「二条老师，请坚持……好好……休息！」；
      `SIM_MOVIE_AT=1200` 截图 1280×720 紫色云层画面正常，无 UI 残留。
    - `0001_N4_0080_010`：`movie01.mpg` 音频 1,547,381 帧（35.09s）解码成功，
      播放 1.54s/29 帧后抓帧正常。
    - `SIM_SKIP=1 SIM_NOWAIT=1` 下跳过影片继续脚本流程。
- **G20/0262 10 槽图层抖动/补间**（官方 `0x42b580` → `0x45a9b0/0x45aaf0/0x45ab50`）：
  - 载荷 13 字节：`u8 slot` + `u16 xs, ys, xe, ye, dur, count` + `u8 mode6`
    （槽位 `this+0x2a8d6a+slot*0x31`；`0x45a9b0` 写入 +9/+b/+f/+11 起止、
    +13/+15 与 +17/+19 的 ±(|start|+|end|) 摆幅、+1d dur、+5 count、+6 mode）。
  - 运动模型（`mode6==0`，脚本唯一用法，`count==1`）：
    - 0..dur：`out = (xs,ys) * t`
    - dur..3dur：`cur = (f13,f17)`，`out = cur*t + (xs,ys)`
    - 3dur..4dur：`cur = (f15,f19)`（count==1 时各 /2），`out = cur*t + (xe,ye)`
    - 4dur 后自动失效归零；实际 `(xs,ys,xe,ye,dur,count)=(0,30,0,0,300,1)`
      即 0→30px（300ms）→0（600ms）→15px（300ms）收尾。
  - 官方消费：`0x418960` 按各层映射读取槽位抵消 `this+0x2a8f54/58`，并在
    `0x418a20` 叠到层绘制坐标；本模拟器 `engine.c` 保存 `g_shake[10]` 与
    `vm_shake_slot_get()`，`main.c` `shake_tick()` 每帧求值，偏移叠加到
    `0x6e` 动画层（ai%10）、静态角色层（ci）与 `000c/006b` CG 层（slot 0）。
  - 实测 `0314_K1_0222_040[17]`：`[gfx] SHAKE slot=0 xs=0 ys=30 xe=0 ye=0 dur=300 count=1 mode=0`，
    后续 `[22]/[24]` 重触发正常；`006e` 角色动画层按偏移抖动。

## 渲染后端自动选择：Vulkan → GLES3 → GLES2 → OpenGL → software (v3.48)

- `main.c` 此前使用 `SDL_CreateRenderer(win, NULL)`，SDL3 默认依次尝试回退，
  本机实际落到 `opengl`。现新增 `create_best_renderer()`，按固定优先级选择：
  1. `vulkan`（SDL Vulkan 渲染器）；
  2. `gles3`：`opengles2` 渲染器 + `SDL_GL_CONTEXT_PROFILE_MASK=ES`、
     `SDL_GL_CONTEXT_MAJOR_VERSION=3`，创建后通过 `SDL_GL_GetAttribute()` 校验
     确实拿到 ES 3.x 上下文，否则销毁回退；
  3. `gles2`：同上，请求 ES 2.0；
  4. `opengl`；
  5. `software`。
- SDL3 的 `opengles2` 渲染器只有在窗口带 `SDL_WINDOW_OPENGL` 标志时才会应用
  ES profile/版本属性（不带标志时两次请求都得到 2.0 上下文）。因此窗口以
  `SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL` 创建；若视频驱动不支持 GL
  （如 `SDL_VIDEODRIVER=dummy` 会拒绝该标志），则清除错误后用普通窗口重建，
  继续尝试 Vulkan / software 回退。
- 覆盖方式：`SIM_RENDERER=vulkan|gles3|gles2|opengl|software` 强制单一后端
  （不可用时启动失败并输出 `SDL_CreateRenderer` 错误）；未设置时若存在
  `SDL_RENDER_DRIVER` 环境变量则交给 SDL 按其列表顺序尝试；启动日志固定打印
  `[render] backend=<label> (<SDL renderer name>)`。
- 实测（Xvfb `:97` 与真实 Wayland 会话）：
  - 默认：`[render] backend=vulkan (vulkan)`，`90_01_opening` 截图正常（真实
    Wayland 下同样为 vulkan，画面与 GL 后端一致）；
  - `SIM_RENDERER=gles3` → `backend=gles3 (opengles2)`，
    `SIM_RENDERER=gles2` → `backend=gles2 (opengles2)`，均已通过 ES 版本校验；
  - `SIM_RENDERER=opengl` → `opengl`，`software` → `software`，均正常出帧；
  - `SDL_RENDER_DRIVER=opengles2` → `backend=opengles2 (opengles2)`；
  - `SDL_VIDEODRIVER=dummy`（无 GPU/GL）：自动重建普通窗口并回退
    `[render] backend=software (software)`，正常生成截图。
- 注意：全部绘制仍走 SDL_Renderer API；切换到 Vulkan/GLES 后文字栅格化、
  影片/GRP 解码仍在 CPU，与 v3.47 说明一致。

## 角色表情合成白色接缝修复 (v3.49)

- **现象**：《冥刻學園胎動編》キャラクター鑑賞（例如 桐華 / 裸 / 照れる）中，
  眼睛、嘴巴、脸颊边界出现明显的白色/亮色锯齿接缝线；游戏内立绘的同一表情层
  在缩放显示时也有轻微白边。
- **根因**：GRP 图像的颜色平面（R/G/B）与 alpha 平面彼此独立，表情叠加层
  （如 `C02a_00_0_0_0_14`，233×137）不透明区域之外的全透明像素 RGB 被填成纯白：
  实测 16,018 个 alpha=0 像素中 15,331 个 RGB=(255,255,255)，而 alpha 过渡像素仅
  77 个；基础立绘 `C02a_00_0_0_0_00` 的 801,128 个透明像素中也有 63,593 个纯白。
  模拟器以直通 alpha（`SDL_BLENDMODE_BLEND`）上传纹理，角色鉴赏把 743×2048 画布
  缩放到约 0.43× 时双线性过滤会同时采样不透明边缘像素与相邻的纯白透明像素，
  `RGB` 被白色拉高而 `alpha` 下降，在合成后形成亮色轮廓；alpha 边界稀疏处
  即呈现截图中的锯齿细线。
- **修复**（`sdl3/grpimg.c`）：`ui_load()` 组装完 RGBA 后，若图像带 alpha 平面
  则调用 `bleed_transparent_rgb()`：仅对 `alpha==0` 的像素，取其 8 邻域内
  `alpha>0` 像素的 alpha 加权平均 RGB 回填，保持 alpha=0 不变。双线性滤波的
  采样半径最多 1 texel，因此一圈颜色外扩即可消除白色污染，同时保留原有直通
  alpha 混合与所有绘制路径，不会引入暗边；基础立绘/UI 图层的透明边缘同样受益。
- **实测**：
  - `view` 脚本点击 CHARA01（逻辑坐标 620,413）进入角色鉴赏，再右移 6 次角色
    （1235,55）、13 次表情（1235,143）得到 桐華/裸/照れる，修复前放大截图可见
    眼睛/嘴/脸颊周围白色锯齿轮廓；同输入重跑后亮线消失，边缘与肤色连续，角色
    其他部分逐像素风格一致。
  - 回归：2018《巨乳エルフ母娘催眠》`90_01_opening`、胎動編 `0102_K0_0020_010`
    / `0015_N4_0160_013`、旧作 `start` 均正常出帧，无报错或新伪影。

## 标题开场 G20/0008 纵向卷动修复 (v3.50)

- **现象**：《ようこそスケベエルフの森へ》开场从品牌标志白屏进入标题/菜单时画面像直接闪切，
  标题立绘没有原版的“从下向上卷动”开场；Linux 与 Switch 均复现。
- **原版实测**（Lutris 原版录屏逐帧模板匹配）：`start_title[5] G20/0008 title1`
  `args=[2,0,-480,0,0,30464]`，`title1` 为 1280×1400 长图：
  - 扫描从 `y=-480` 线性上移到 `y=0`（画面内容向下移动，即从下向上卷动），
    时长 30464ms（实测斜率 480px/30.464s）；
  - 卷动期间脚本在 1s 后切换 `G20/0000 title1_2 (mode=0x20)`、`title2 (mode=0)` 并显示
    标题菜单，但都被卷动图遮住；卷动时长结束（`el>=dur`）后效果层自动移除，露出
    `title2` 与标题菜单。
- **原实现问题**：
  1. 纵向偏移写死为 `yoff = -(sh-WIN_H)*p`（从 0 到 -680，方向反了且忽略了
     `args[2]` 起始偏移）；
  2. `G20/0000/0001/0002` 背景切换无条件清空 `g_fx_name`，脚本 1s 后的
     `title1_2/title2` 立刻把 30s 卷动掐断，导致画面直接闪切到标题屏；
  3. FX 层画在角色/菜单之前，卷动期间标题按钮/logo 会露在上层；
  4. 卷动结束后效果层不会自动结束。
- **修复**：
  - `engine.c`：`G20/0008` 的 mode 2 卷动层不再被背景切换清除（其它 mode 保持原
    逻辑）；新增 `vm_fx_end()` 供效果时长结束时移除图层。
  - `main.c`：`fx_scroll_eval()` 按 `args[2]`（有符号 i16，限制在
    `[-(sh-WIN_H), 0]`）与 `args[5]` 计算 `y = y0*(1-el/dur)`，`el>=dur` 时调用
    `vm_fx_end()`；新增 `draw_fx_scroll_top()` 在所有 UI/菜单/对话框之后、
    `draw_flash_overlay()` 之前绘制该层；卷动期间事件循环忽略输入（QUIT 除外）。
  - 额外保留 `--renderer=<name>` 参数与 `sdmc:/switch/lune_gles3.flag` 强制 GLES3
    的调试开关及每秒 `[diag]` 文本缓存统计（Switch 定位渲染问题用）。
- **验证**（Linux `lune-debug` + `SIM_SHOT`）：
  - 11.6s/12.25s：画面为 `title1` 底部金发少女特写，第二帧内容下移，与参考录屏 2.8s 对齐；
  - 42.0s：卷动仍在进行（接近顶部、无 logo/菜单）；43.4s（超过 30.464s）：露出
    `title2` + 标题 logo/菜单，与参考录屏 33.86s→34.1s 的时序/画面一致；
  - 其它作品 `巨乳エルフ母娘催眠` 的 mode 1 `G20/0008 fm_003_0001` 路径不受影响。


## 标题卷动点击跳过、backlog 禁用场景与统一调试开关 (v3.51)

- **标题开场卷动可点击跳过**：`G20/0008` mode 2 卷动期间，鼠标左键按下即调用
  `vm_fx_end()` 结束特效层并露出当前背景/标题菜单（同一次点击被消费），其余输入
  继续屏蔽；触摸点击在 Switch 上同样被转换为鼠标左键事件，因此也生效。
- **backlog（回想）禁用场景**：
  - 根据原版行为，启动 info/attention 画面（`g_before_title`）、标题画面
    （`title_menu_state`）、SYSTEM 画面打开时（`g_sys_open`）、状态/info 浮层
    （`EV_STATUS`）均不允许打开 backlog；
  - `ui_action("BACKLOG")` 统一改用 `ext_twb_allowed()` 守卫；键盘 `L` 与鼠标滚轮
    上滚打开 backlog 增加 `g_before_title` / `title_menu_state` 判断；底部工具栏
    点击循环也改用 `ext_twb_allowed()`，避免标题/启动 info 画面下误触隐藏按钮；
  - 实测：2.6s info 画面注入 `key:l@1500` 仍停留在免责声明画面；标题画面注入 `L`
    仍停留标题画面。
- **调试开关统一**：`VN_DEBUG=1`（vnrun-debug 或 NRO 文件名含 `debug`）打开
  `lune_logf()` 全部诊断输出（`[render]`/`[nx]`/`[SW_PAD]`/`[CURSOR]`/`[diag]` 等）
  以及 `SIM_TRACE` 跟踪；`VN_DEBUG=0`（干净 vnrun / 普通 NRO）仅保留致命错误。
  `lune_logf()` 在 debug.c 中集中实现，所有原 `fprintf(stderr, ...)` 诊断输出已迁移，
  致命启动错误（SDL 初始化/窗口/字体/配置/vm 初始化失败）仍直接输出到 stderr。
