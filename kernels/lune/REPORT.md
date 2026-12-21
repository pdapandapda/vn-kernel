# 冥刻学園受胎偏 逆向记录与模拟器 v0.1

## 一、汉化版 exe 的壳

- `冥刻学園受胎偏_chs_gpt3.5.exe` 是在原版 exe 外套了 Enigma Protector。
- 原版 4 个节区和原版几乎一致：`.rdata`、`.rsrc` 相同，`.text` 差 1 字节，`.data` 差 26 字节。
- 壳节：`.enigma1`（RVA 0xbd2000，raw 0x2bc000），`.enigma2`（RVA 0xbd3000，raw 0x47000）。
- 导入表是 Enigma 加载器风格：VirtualProtectEx、WriteProcessMemory、ZwProtectVirtualMemory、QueryDosDeviceW、CreateStreamOnHGlobal 等。
- 所以引擎代码直接看原版 `冥刻学園受胎偏.exe`，汉化数据与 hook 藏在壳节里。

## 二、脚本虚拟机

- 单步执行函数：`0x4260a0`。
- 取值函数：`0x42dec0`、`0x42df00`、`0x42d500`，把一条指令读入栈上 0x1008 字节结构体。
- 结构体 +4 的 16 位为指令组，范围 0x00..0x50，分发表在 `0x4262a8` / `0x4262c4`：

| 组 | 处理函数 |
|---|---|
| 0x00 | 0x426320 |
| 0x10 | 0x426970 |
| 0x20 | 0x4282c0 |
| 0x30 | 0x42af00 |
| 0x40 | 0x42b680 |
| 0x50 | 0x426279 到 0x42bd10 |

- 每个处理函数再取结构体 +6 的 16 位作组内操作码，各有二级分发表：
  - 0x00 组：`0x4268f0` / `0x42691c`
  - 0x10 组：`0x427f40` / `0x427fa4`
  - 0x20 组：`0x42ad6c`
  - 0x30 组：`0x42b504` / `0x42b51c`
  - 0x40 组：`0x42bc8c` / `0x42bcb8`
- 资源加载大函数从 `0x4063e0` 开始，内含 `script/%s.sct`、`srp.pac`、`effect/%s.grp` 等路径模板。

## 三、srp.pac 指令格式

- PAC 头 7 字节：u16 条目数、u8 文件名长度 16、u32 数据区偏移。
- 索引每条 28 字节：16 字节名、u32 偏移、u32 零、u32 大小。
- 每个脚本条目：4 字节头，随后是指令流。每条指令：

```
u16 len      # 后续 body 长度
u16 group    # 0x00 / 0x10 / 0x20 / 0x30 / 0x40 / 0x50
u16 op       # 组内操作码
u8  data[len-4]  # 每字节高低半字节交换后才是 Shift-JIS 文本或参数
```

- 全包 59337 条指令，分布：G00 34129、G10 10202、G20 7732、G50 3715、G30 3229、G40 323。
- 另有 6 个明文宏配置条目：[HCG]、[FILEMACRO]、[GAMESYSTEM] 等。

## 四、已确认的指令含义

| 组 | 操作码 | 含义 | 解码示例 |
|---|---|---|---|
| 00 | 00 | 旁白文本 | 目覚めた僕がいたのは、見慣れない場所だった。 |
| 00 | 02 | 角色名 + 台词 | ＄β,……あ |
| 00 | 03 | 角色名 + 台词 + 附加编号 | ？？？,あら、起きましたか、＄α先生？,C07a00010001 |
| 10 | 00 | 标签定义 | LABEL01、N0_0030_011 |
| 10 | 01 | 跳转，kind 1 本脚本标签，kind 2 脚本名 | 01 01 N0_0030_013 |
| 10 | 02 | 调用脚本并压栈，支持逗号参数 | 02 02 effect,effect blackout_short |
| 10 | 03 | 返回 |
| 10 | 04 | 条件跳转标签（v0 按无条件执行） |
| 10 | 14 | 选项列表，后跟若干“d文本,标签” | d覚えていると嘘をつく,N0_0030_011 |

## 五、特效实现线索

- 脚本用 G10 OP02 命令串 `effect,effect 名称` 触发特效，同时有名为 effect 的脚本条目。
- 资源路径模板 `effect/%s.grp`、`effect/%s.tga`，字符串地址 0x4cf6e8、0x4cf6f8。
- 全部脚本里出现过的特效名：
  - syasei 224 次
  - zechou 83 次
  - blackout_short 80 次
  - between 77 次
  - blackout_long 64 次
  - siofuki 39 次
  - between2 27 次
  - syanyu 12 次
  - siten_kirikae 9 次
  - haka 7 次
  - scene_end 2 次
  - kaisou 2 次

## 六、模拟器文件

- pe_util.py：PE 与反汇编辅助
- srp.py：PAC 与 SRP 解码
- vm.py：脚本虚拟机 v0.1

运行方式：

```
python3 vm.py 90_00_n0 --auto --max=6000
python3 vm.py 90_00_n0 --trace
```

v0 已实现标签、跳转、调用、返回、选项和对话，可自动走完开场并看到 6 个选项；
G20、G30、G40、G50 数值类指令目前仅记录日志。

## 七、SDL3 前端 (C 实现)

- 目录 `sdl3/`，`engine.c` 负责 pac 读取与 VM，`main.c` 负责 SDL3 + SDL3_ttf 渲染。
- 编译：在 `sdl3/` 下 `make`，依赖 pkg-config sdl3 与 -lSDL3_ttf。
- 已实现文字框、角色名框、选项面板、标题/音效提示条、自动播放与截图。
- 运行参数和按键见 `sdl3/README.md`。

## 八、GRP 图像格式与资产驱动 UI

### GRP 结构

- 32 字节头：
  - u16 mode: 0x0101=24bpp, 0x0102=32bpp, 0xf002=空层（仅 32 字节）
  - u16 canvas_w, u16 canvas_h, u16 bpp
  - u16 x0, u16 x1, u16 y0, u16 y1
  - u32 chunk_size[4]（按通道，24bpp 时 chunk0=0）
- 尺寸：W = x1 - x0，H = y1 - y0；放置坐标 place = (x0, y0)
- 每通道独立 RLE：
  - 控制字节 c：cnt = c & 0x7f
  - c < 0x80：后面 cnt 字节为直通数据
  - c >= 0x80：后跟 1 字节值，重复 cnt 次
  - cnt == 0 且 c>=0x80 时额外跳 1 字节
- 通道顺序：chunk0=A，chunk1=R，chunk2=G，chunk3=B（32bpp 四通道）；24bpp 三通道时 chunk1/2/3 = R/G/B，A=255
- 解码后需垂直翻转（存储为 bottom-up）

### 反汇编定位

- 函数 0x4038a0：GRP 解码入口（按头部第 2 字节分派）
- 函数 0x405980：单通道 RLE 解码（逐字节写入 4 字节步长像素）
- 0x40c750：图片加载，调用 0x4038a0
- 0x40cb80 / 0x40cbd0：头部校验与纹理上传

### SDL3 端资产驱动

- grpimg.c：Agrd.pac 索引 + GRP 解析 + RLE 解码
- ui_assets.c：按名字缓存 SDL_Texture
- 对白底图：sys_window_base（按资产 alpha/渐变绘制，并调制为深色）
- 选择支：脚本 OP G10/0x2b 解析出 base/button 资产名（如 2_Select_base, 2_Select_button）（fallback 同名）
- 不再绘制任何手写 box；仅由字体渲染文字并着色选中项

## 九、背景与立绘接入 (v0.3)

- G20/OP=0x0000：按名切换背景/全屏图层，名称在数据第 3 字节起（如 `BG0100_b`、`eyecatch_101`）。
- G20/OP=0x00cb：角色立绘列表。格式 `[flags:u16][count:u8],[fm_名字/x/sx/sy]...`
  - 去掉 `fm_` 前缀得到资产名，如 `C07a_01_0_0_0_110`
  - 资产在 Bgrd.pac / grd_2.pac 中查名；不存在时取最后一段 `_110` 换为 `_00` 得到素体立绘 `C07a_01_0_0_0_00`
  - 绘制：有效缩放 = sx * 0.5，x 居中于 640+x，底部对齐 720（素体 449x1975 在 0.72 下显示高度约 711）
- ui_assets.c 纹理缓存扩大到 256；未知资产（如 `bl` 淡入层）保留上一张有效背景，不再清空
- 主程序渲染顺序：渐变底 -> 当前背景 -> 立绘 -> 对白/选择支资产 -> HUD
- 新增环境变量 SIM_AUTO_MS（自动翻页毫秒数，快速测试用）

## 十、立绘表情叠加层对齐方案 (v0.4)

- `_charafilemacro` 明文映射表（srp.pac 中）给出每个 `fm_` 指令名对应的图层列表：
  `fm_C07a_01_0_0_0_110 = C07a_01_0_0_0_00 / C07a_00_0_0_0_110`（底图 / 表情层）
- 对齐坐标：所有图层 asset 共用同一个画布尺寸 canvas_w x canvas_h（C07a 为 601x2048）
  头字段 @8,@10,@12,@14 = 图层裁切矩形 (x0,x1,y0,y1)，y 为 bottom-up：
  解码后的 top-down 图层应贴在画布 (x0, canvas_h - y1)
- 示例：底图 C07a_01_0_0_0_00 rect=(66,542,18,2018) → 画布 (66, 30)
  表情层 C07a_00_0_0_0_110 rect=(229,363,1725,1880) → 画布 (229, 168)
  两层叠放后眼睛/嘴/腮红正好落在素体脸部
- 屏幕变换：画布缩放 sc = 0.5 * command.sx；画布中心 x = 640 + command.x；画布底对齐 720
  每层屏幕位置 = (canvas_left + x0 * sc, canvas_top + (canvas_h - y1) * sc)
- 实现：grpimg.c 加载 _charafilemacro；main.c 逐层贴图；ui_draw_scaled 改为带 src 裁剪的绘制
- SDL 软件渲染注意：目标矩形 y<0 时该版本 SDL_RenderTexture 会丢弃 alpha 混合导致透明区变黑，
  必须用 src/dst 裁剪切进屏幕内

## 十一、按 Lutris 实机录像校准布局 (v0.5)

参考录像 /home/pda/Videos/2026-12-20_05-49-10.mp4（1920x1080 = 1280x720 的 1.5 倍），逐帧实测：

- 立绘：G20/0xcb 的 `name/cx/sx/sy` 中 sx 就是最终缩放（0.72，不是 0.5 倍）；
  画布中心 x=640，画布底 y=1520（2048 高画布在 0.72 下画布顶 y≈45，与录像模板匹配一致）
- 对白窗口底图 sys_window_base：canvas 1280x257 底部对齐 (y=463)，内部 place_top=76 → 渐变起点 y=539
- 装饰分隔线 sys_window_menu_b01：canvas 1280x78 底部对齐 (y=642)，place_x=201 → 绘制 (201,642)
- 底部按钮栏 sys_window_button01：取 sprite 行 y=263..281，按钮按录像顺序重排并绘制在
  y=695：[Q.save 288][Q.load 394][system 499][log 613][voice 718][skip 825][auto 929][clear 1037]
  （sheet 内 log/system 顺序与实机相反，说明引擎按按钮 ID 单元摆放，不是整行拷贝）
- 文字：字号 24，x=228；角色名 y=573、对白 y=610（离屏字形顶 583/610）；
  角色/主角台词自动加「」括号，旁白不加；白字 + 深色阴影
- 点击提示：sys_click_wait 为 28 帧 36x36 动画，绘制在 (1104,642)
- 选择菜单：2_Select_base canvas 1280x720 底部对齐，place_top=190（面板 y190..509）；
  四个花纹下划线中心 x=[389,915]、行顶 y(image)=[107,192]；选项按 2 列布局居中其上
- 调试 HUD/提示条默认隐藏，SIM_HUD=1 才显示

## 十二、布局来源：srp.pac 尾部配置 (v0.6，取代第十一节的手工校准值)

`srp.pac` 末尾（`_var` 条目尾部到 EOF）是 u16 长度前缀的 Shift-JIS 行配置，
从 `[GAMESYSTEM]` 开始，含 `[MESSAGEWINDOW] [MENU] [MAPMENU] [MAPMENU03] [BACKLOG] [SAVE] [LOAD] [SYSTEM] [SELECT]` 等段。
新增 `sdl3/cfg.c` 解析并供前端查询，已移除 main.c 中的手写布局数组：

- `[GAMESYSTEM]`: DEF_WINDOW_WIDTH/HEIGHT=1280,720, CHARA_SPR_LEFT/RIGHT 等
- `[MESSAGEWINDOW]`:
  - MW_DRAW_POS_X/Y=0,463, MW_DRAW_WIDTH/HEIGHT=1280,257
  - TEXT_FONT=26, TEXT_COLOR=ffffff, TEXT_DRAW_POS_X/Y=220,137（相对窗口）, TEXT_DRAW_NEXT=26
  - NP_DRAW_POS_X/Y=226,114, NAME_DRAW_PLUS_X/Y
  - CW_DRAW_POS_X/Y=1103,177, W/H=36, TIME=50, PAT=28（点击动画）
  - TWM_WIDTH_02/HEIGHT_02=1280,78（底栏画布）
  - TWB_*=enable,group,x,y,src_x,src_y,w,h；group=2 为底栏按钮，例：
    QSAVE x=277, QLOAD 383, SYSTEM 489, BACKLOG 595, VOICE 701, SKIP 807, AUTO 913, CLOSE 1019，
    y=46（相对 78 高底栏画布），src=(0/106/...,192,106,32)
- `[SELECT]`: SELECT_WIDTH=928, SELECT_HEIGHT=67, SELECT_POSY=280, SELECT_NEXT_X=0, SELECT_NEXT_Y=4,
  SELECT_TEXT_PLUS_X/Y=0/0, SELECT_TEXT_FONT_SIZE=24；选项为单列纵向列表，花纹装饰在选项两侧
- 立绘: G20/0xcb 的 cx 用公式 bottom = DEF_WINDOW_WIDTH - cx，center_x=MW_DRAW_POS_X + MW_DRAW_WIDTH/2，scale=sx
- TTF 以 Noto Sans CJK 代替 MS Gothic，point size 取配置字号×0.92（字形宽度补偿，仍由配置派生）

## 十三、[SYSTEM] 与 [MENU] 配置驱动 (v0.7)

- `[SYSTEM]`: 配置段解析 `SYSTEM_PAGE_MAX` 与全部 `SYSTEM_PARTS_<页><件>`（含 `SYSTEM_PARTS_99xx` 公共页签/底部按钮）。
  每项格式：`flag,name,kind,x,y,a,b,w,h,n1,n2,mode,dx,dy,sdx,sdy,...`，其中按钮图元来自
  `sys_system_button_01` 精灵图，按 `(a+i*sdx, b+i*sdy, w,h)` 裁剪绘制到 `(x+i*dx, y+i*dy)`。
  - 页面底图：`sys_system_base_%02d`（按自身 canvas/place 元数据贴到 1280x720）
  - `SW_GROUP`：n1 个按钮（如 S_PAGE 5 个页签、S_TEXTSPEED 10 档、S_NS_MODE 3 项）
  - `SW_ONE`：单按钮（S_FONT_SELECT、S_GAME/TITLE/END 等）
  - 运行：按 S 打开/关闭系统菜单，上下键换页；`SIM_SYS=n` 可直接打开第 n 页
- `[MENU]`: 读取全部 `TWB_*`（格式 `enable,x,y,src_x,src_y,w,h`）存入 MenuBtn 表
  （图标条资源未在 Agrd.pac 中找到 32x32 图集，本版仅完成配置读取与数据结构，不显示）。
- 未实现：`SW_SLIDE`（滑块）只保留底图轨道，尚未绘制滑块条和当前值。

## 十四、实际启动流程与启动脚本 (v0.8)

- 没有额外独立的外部启动脚本文件。原版 exe 启动时：
  1. 资源初始化 `0x4063e0` 构建资源名表：字符串表在 `0x4cf740..0x4cf868`，
     含 `Bgrd.pac`、`Agrd.pac`、`grd_2.pac`、`srp.pac` 以及可选 `srp_2..srp_10` 等；
     `srp.pac` 字符串位于 `0x4cf77c`，唯一 xref 为 `0x406494`。
  2. 启动例程 `0x425900` 先调 `0x42cc30`，然后 `push 0x4d7970`（字符串 `"start"`）
     调 `0x425ac0` 加载并执行脚本；`0x425ac6` 还检查特殊后缀 `_image_script`（`0x4d7978`）。
- 总结：是 exe 直接打开 `srp.pac`，再按写死的入口名 `start` 加载入口脚本；不是由 `start` 的 `0x4d7970` 去引用 `srp.pac`。
- `start` 脚本内容（srp.pac 中 size 764）：初始化音频/状态，加载 `attention`、logo、`title2`、`wh`，调用 `brand_call`、`start_title`、`title_call`，进入 `TITLE` 流程；菜单项定义在 `G10/0x32`：START(227,275,195,51)、LOAD(242,342,167,49)、OMAKE(227,402,195,51)、END(260,472,129,46)、HOME_PAGE(128,532,401,56)；START 分支调用 `sys_name_change` 和 `90_00_N0`。
- SDL3 模拟器默认入口已从 `90_00_n0` 改为 `start`，实测默认运行直接显示真实标题画面（START/LOAD/EXTRA/QUIT/GO TO HOMEPAGE 菜单）。

## 十五、按 start 脚本重跑验证 (v0.9)

- 模拟器默认入口 `start` 已可完整跑通：标题画面 -> 自动选 START -> sys_name_change/过渡 -> 90_00_N0 开场保健室剧情 -> 后续对白/走廊场景。
- 新增标题菜单支持：解析 `G10/0x32` 菜单项矩形与标签（START/LOAD/OMAKE/END/HOME_PAGE），`G10/0x28` 返回 EV_MENU；自动模式选第 0 项并按标签跳转当前脚本对应 label；鼠标可按 `G10/0x32` 记录的矩形命中。
- 修复脚本名大小写：`start` 跳转目标写作 `90_00_N0`，而 srp.pac 条目为 `90_00_n0`；VM 的脚本查找改为不区分大小写。
- 多行对白行距改用 TTF 字体行高计算（原配置 26 是位图字体行距，TTF 直接沿用会重叠）。
- 验证截图：/tmp/final_start_300.png（标题）、/tmp/final_start_3200.png（开场「あ、大丈夫ですよ…」）、/tmp/final_start_4300.png（旁白两行）、/tmp/final_start_5600.png、/tmp/final_start_7800.png（走廊）。

## 十六、音频资源导入与播放 (v1.0)

之前只做了画面，音频 pac 完全没接入。现已新增 `sdl3/audio.c` / `audio.h`（Makefile 加 `vorbisfile` 与 `audio.c`）：

- 资源与格式（按 exe 字符串表中的路径规则与文件头实测）：
  - `mus.pac`（23 首 BGM）：自定义 `.snd`，条目头 9 字节：`0x44('D') + u32 loop_offset_bytes + u32 data_bytes`，
    后接 44.1kHz 立体声 s16le 原始 PCM；`loop_offset` 为循环起点字节偏移（0 表示整首循环）
  - `se.pac`（795 条 SE，含 `SEH_*` 与 `SE_*`）、`sse.pac`（23 条系统 SE）、`vic.pac`（12679 条语音，含 `C01a_bland/name/title` 等品牌音）、`vic_2.pac`（295 条补充语音）：均为 Ogg Vorbis，用 libvorbisfile 内存回调解码，统一转 44.1kHz 立体声 s16（非 44.1k 的 sse 做线性重采样，单声道复制双声道）
- G30 声音指令语义（按脚本载荷解析）：
  - `0x0000` 播放 BGM（名字在载荷 +4，如 `BGM13`）；`0x0001` 停止 BGM；`0x0002` 设置 BGM 音量（u16，10000=满，脚本里见 3000/5000/10000）
  - `0x00c8/0x012c/0x012d/0x0130/0x0191` 播放 SE（名字在载荷 +4，如 `se_0006`/`SEH_E_001`，在 se.pac/sse.pac/vic 中大小写不敏感查找）
  - `0x0064` 播放特殊语音（载荷即名字，如 `c01a_bland`，在 vic.pac 中匹配到 `C01a_bland`）
  - `0x00ca/0x012e` 停止全部 SE；`0x0192` 停止语音；`0x0384` 静默忽略
  - 对白事件 `ev.voice`（如 `C07a02240030`）触发语音播放；下一句无语音时自动停止旧语音
- 混音：SDL3 `SDL_OpenAudioDeviceStream` 44.1kHz/立体声/S16 推流模式，主循环 `audio_pump()` 维持约 0.5s 队列；
  16 路 SE 并行通道 + 1 路语音通道 + BGM 循环，总输出 0.85 衰减后硬限幅
- 验证（`SDL_AUDIODRIVER=dummy` + `SIM_AUDIO_DUMP` 抓取混音）：
  - 启动日志确认 5 个 pac 全部打开，标题 BGM01、品牌语音、开场 BGM13 与连续 7 句对白语音、SE 均正确触发
  - 混音 3.8s 转储峰值为满幅、RMS≈4947、削波样本 0.07%，转成 wav 可被 ffprobe 正常识别
  - `SIM_TRACE=1` 可看 `[audio]` 加载/播放日志，`SIM_AUDIO_STAT=1` 退出时打印混音帧数与峰值

## 十七、srp.pac 完整解包 (unpack_srp.py)

- 新增 `unpack_srp.py`，把 `srp.pac` 全部 361 个条目解包到 `srp_unpacked/`，并打包 `srp_unpacked.zip`（约 4.5MB）：
  - `raw/<name>.bin`：条目原始字节
  - `scripts/<name>.txt`：355 个脚本的指令级可读列表（令牌序号、条目内偏移、组/操作码、操作数与文本；G10 的 LABEL 目标解析为 `-> #N`）
  - `transcripts/<name>.txt`：355 个脚本的纯对白/选项文本
  - `macros/<name>.txt`：6 个文本宏条目（`_system`、`_var`、`_filemacro`、`_charaview`、`_charafilemacro`、`_roulette_select`）逐行文本
  - `index.tsv`：名称/类型/偏移/大小/令牌数/文件
- 格式校验：355 个脚本头部的 u32 令牌数与实际解析数全部一致，令牌流结束偏移与条目长度全部一致，共 59330 条指令；载荷均为逐字节半字节交换 + CP932 文本
- 复核发现源脚本本身有 3 处跳转目标与条目名不完全一致（如 `N2_0014_13` 实际条目为 `N2_0014_013`、`N2_0021_002` 仅存在 `N2_0021_001`）；解包列表按源数据原样保留

## 十八、配置驱动的 QSAVE/QLOAD/SKIP (v1.1)

反汇编 exe 确认的引擎机制：
- 存档槽位：`0x4527f0(slot, mode)` 写存档、`0x452d00(slot, mode)` 读存档，文件名格式 `%ssavedata.%03d`，缩略图 `%ssavedata%03d.bmp`；
  动作码 0x21 = 快速存档（slot 999, mode 0），0x31 = 快速读档（slot 999），0x30/0x20 为存档界面选槽读写，0x22 为继承存档，自动槽位 998。exe 的存档正文是引擎内存快照（约 2MB）。
- 界面按钮来自 `[MESSAGEWINDOW]` 的 `TWB_*`（`enable,group,x,y,src_x,src_y,w,h`，group=2 为底栏按钮），
  exe 以 `TWB_QSAVE/TWB_QLOAD/TWB_SKIP/TWB_AUTO/...` 名称识别；`SYSTEM` 段提供 `SYS_DEF_*` 默认设置
  （`SYS_DEF_AUTOSPEED`、`SYS_DEF_V_SKIP`、`SYS_DEF_S_SKIP` 等）。
- 跳过/自动设置字段：`SYS_DEF_SKIP`、`SYS_DEF_S_SKIP`(选择支停止)、`SYS_DEF_E_SKIP`(事件停止)、`SYS_DEF_H_SKIP`(H停止)、`SYS_DEF_V_SKIP`(语音停止)。

本模拟器实现（全部按 pattern 读取配置，不针对单一脚本名）：
- 底栏按钮：启动时扫描 `[MESSAGEWINDOW]` 内所有 `TWB_*`（group=2）生成可点击矩形与绘制表，
  动作由 key 去掉 `TWB_` 前缀后的后缀决定（`QSAVE/QLOAD/SKIP/AUTO/SYSTEM/VOICE/...`），位置/热区完全来自配置。
- QSAVE/QLOAD：读写 `save/savedata.999` 与 `save/savedata999.bmp`（自定义游戏目录可用 `SIM_SAVE_DIR` 覆盖）；
  首次覆盖非本模拟器格式的旧存档会先备份为 `.orig`。快照内容：当前脚本名/ip/调用栈、菜单基名/按钮名、背景名、
  立绘槽位、标题菜单项、选项标签、当前 Event（含对白/人名/语音/选项）、BGM 名与播放帧位置；
  缩略图尺寸取 `[SAVE] SAVE_THUM_SIZE`（默认 128x72）。
- 读档：`engine.c` 的 `vm_serialize/vm_deserialize` 恢复 VM 状态并重新解析脚本名；`audio_restore_bgm` 按存档的 BGM 与位置恢复音乐；
  清空背景缓存后按存档背景重绘；读档后关闭 skip/auto。
- SKIP：点击 `TWB_SKIP` 切换；开启后每帧快速推进 EV_TEXT，遇到 EV_CHOICE/EV_MENU/EV_END 自动停止；
  若 `[SYSTEM] SYS_DEF_V_SKIP` 非 0 则在带语音的台词停下；AUTO 速度取 `SYS_DEF_AUTOSPEED`（1..10 映射到 2200..400ms），
  `SYS_DEF_TEXTSPEED` 同样可读。
- 调试：`SIM_TRACE=1` 打印 `[save]`/`[ui]`；`SIM_QSAVE_AT`/`SIM_QLOAD_AT`/`SIM_SKIP_AT`（毫秒）可无头触发同一动作函数。
- 验证：在 `BG1000_c + BGM13` 场景 QSAVE（bg=BGM13 pos=53248），新进程启动后 QLOAD，
  截图与存档时帧像素差异 <0.02%，日志确认 `[audio] BGM BGM13` 触发且恢复位置；缩略图生成 128x72 BMP；skip 测试 5s 内推进约 700 条指令并持续播放语音/背景。
- 限制：存档格式为本模拟器的紧凑状态快照（非原 exe 的 2MB 内存镜像），不能直接读取原版 savedata；
  原版 H/E 事件因本 VM 尚未解析对应标志，仅实现了选择支/语音停止与速度设置。

## 十九、开场 OP / 结局 ED 演出播放 (v1.2)

资源核对：游戏目录中没有 `mov.pac/mov_*.pac` 或 `movie/` 视频文件（exe 中虽有 DirectShow 影片播放模块与 `mov.pac` 路径表，但本作未附带影片资源）。
本作的 OP/ED 是脚本驱动的图像演出：
- 开场（`start` → `start_title`）：`attention`（6s 警告画面）→ `logo`（1s 品牌标）→ `brand_call`（4s 语音）→ `start_title`
  的 `BG wh` + `G20/0x0008 title1` 标题动画（1s）→ `BG title2` 淡入标题菜单；BGM01 同步播放。
- 结局（`90_05_end` 调用 `staffroll`）：BGM20 + `staff00`…`staff15` 逐张等待 9~10 秒并过渡，最后 `BG bl` 淡出、
  停止音频；`90_05_end` 继续结算/解锁/继承存档提示。

新增实现：
- `G50/0x28` 与 `G50/0x29`：从载荷 u32 读取毫秒数，返回 `EV_WAIT` 事件；主循环按真实时间阻塞脚本推进，
  期间继续渲染；点击/空格/ENTER 可跳过单次等待，`SKIP` 模式自动快速通过所有等待；`SIM_NOWAIT=1` 可整体关闭等待（测试用）。
- `G20/0x0000` 背景：记录 mode（第一 u16）；新增特殊背景 `bl`（黑）/`wh`（白）颜色层；
  非 0x0001 的切换按 mode 做交叉淡入（staff 翻页 mode 0x10 用 1.2s，标题/开场用 0.9s，`bl` 淡出 0.7s）。
- `G20/0x0008`：解析 6 个 u16 参数 + 偏移 12 的图像名，作为独立特效层（eyecatch_103、title1）；
  高于屏的图像（title1 1280x1400）做垂直平移，普通图像淡入；背景变更时自动清除该层。
- 快照格式升级为 v2：事件新增 `wait_ms`，VM 快照增加背景 mode、特效层名称与 6 个参数；读档清空过渡/特效状态。
- 验证：开场 1.5s 显示 attention、6.5s logo 交叉淡入、11.2s title1 标题动画、12.8s 标题菜单；
  `staffroll` 1.5s 为 STAFF 标题卡、11.5s 为阵容页、21.5s 为第二页（BGM20 持续播放）；
  `SIM_SKIP_AT` 触发 skip 后 4s 内走完全部 13 段等待并到达 `THE END`；QSAVE/QLOAD 回归像素差 <0.1%。


## 二十、变量系统 / 条件分支 / Backlog / SYSTEM菜单 / G20帧切换 (v1.3)

### 1. 脚本变量与条件分支（反汇编 exe）

- 变量为 7 组 u8 数组，bank 1..7 对应前缀：
  `1 $tmp[256]  2 $glo[256]  3 $map[100]  4 $sta[256]  5 $sys[256]  6 $hsc[2000]  7 $cgv[2000]`
- exe 函数：`0x42db80` 读变量、`0x42da90` 写变量（写时 clamp 0..255）、`0x42dc60` 比较、`0x42dd40` 算术赋值、`0x42d8e0` 清零。
- 指令格式（半字节交换后）：
  - `G50/0x01`（算术赋值，7 字节）：`op, lhsBank, rhsBank, u16 lhsIdx, u16 rhsVal`；op `0='=',1='+=',2='-=',3='*=',4='/=',5='%='`，rhsBank=0 表示常量。
  - `G50/0x02`（条件赋值，14 字节）：前 7 字节条件 + 后 7 字节算术赋值。
  - `G10/0x04`（条件跳转）：`op, lhsBank, rhsBank, u16 lhsIdx, u16 rhsVal, kind, target`；op `0:== 1:!= 2:> 3:< 4:>= 5:<=`；kind=1 本脚本标签、kind=2 加载脚本调用。
  - `G10/0x05`：7 字节条件（仅调试 mini 脚本使用，暂记为空操作）。
  - `G50/0x00`：清空 `$tmp/$glo/$map`；`G50/0x03`：把 `$hsc/$cgv` 全部置 1 或 0（CG/事件已读标记）。
  - `G50/0x14`：设置当前语句基址字段（u16）。
- 已在 `engine.c` 实现 `g_vars[7][2000]`、`vm_var_get/set/bank_name`、`cond_eval`、`var_arith`；快照 v3 一并保存/恢复全部变量。
- 修复效果：`90_00_n0` 开头 `if ($sta[1] == 1) goto LABEL01` 现在按真实变量判断；
  首次进入不出现“跳过开场”选项，直接走 LABEL02 进入剧情。

### 2. G20/0x0002 即时CG帧切换

- `G20/0x0002` 与 `G20/0x0000` 共用背景设置主体（u16 mode + 名称 @+2），用于 H 场景连续 CG 帧
  （如 `fm_064_1001`→`fm_064_1002`…）。现作为即时背景切换（mode=0x0001，无渐变）处理。

### 3. G40 宿主动作回调

- 新增 `vm_set_sys_cb`：`G40/0x0000`（退出游戏）、`G40/0x0017`（打开主页 URL）、
  `G40/0x0014/0x0015`（打开存/读档界面）。目前 0x0000 直接退出模拟器、0x0017 弹出 URL 提示，
  存/读档界面仍未实现（仅占位提示）。

### 4. Backlog 回想界面 + CLOSE 隐藏对话框

- `ui_action` 支持 `TWB_BACKLOG` / `TWB_CLOSE`。
- 对白历史存入 256 条环形缓冲（角色名+文本）；`L` 键或点击底栏 `log` 打开全屏 `sys_backlog_base`。
- 渲染严格按 `[BACKLOG]` 配置：`BACKLOG_POS_X/Y`、`NEXT_X/Y`、`NAME_X/Y`、`BACKLOG_MAX`（每页 4 条）、
  `BACKLOG_RETURN_POS`；文字使用对白字体 32px 行高。
- 操作：滚轮 / ↑↓ / PageUp/PageDown / Home/End 翻页，`ESC` / `L` / 右键 / 点击底部关闭。
- `TWB_CLOSE` 或点击 `clear` 切换隐藏对白框，再点击/按键恢复。
- 调试触发：`SIM_BACKLOG_AT=毫秒`。

### 5. SYSTEM 系统菜单点击、滑块与设置持久化

- `draw_system_screen` 现在记录全部 `SYSTEM_PARTS_*` 控件的屏幕命中矩形（最多 128 个），
  鼠标点击按配置坐标命中；`SW_GROUP`/`SW_ONE` 可点，`SW_SLIDE` 绘制滑块并支持点击定位。
- 设置项语义按部件名识别并生效/持久化：
  - `S_PAGE` 切页；`S_GAME` 返回游戏；`S_TITLE` 返回标题（重置到 `start`）。
  - `S_TEXTSPEED`/`S_AUTOSPEED`（1..10，自动播放延时取 `2400 - speed*200` ms）、`S_NS_MODE`/`S_WS_MODE`、`S_FONT_SELECT`。
  - 二态开关：`S_SKIP`、`S_SKIP_H_STOP`、`S_SKIP_S_STOP`、`S_SKIP_V_STOP`、`S_SKIP_E_STOP`、`S_AUTO_VOICE_CUT`、
    `S_READ_TEXT_COLOR`、`S_VULGAR_WORD`、`S_RCLICK`、`S_BWHEEL`、`S_GRAPHIC`、`S_WINDOW_BASE_DRAW`。
  - 滑块：`S_WINDOW_STAT`（0..255）、`S_SOUND_VOLUME`（0..100，并调用 BGM 音量）、`S_VP_SOUND_DOWN_VOLUME`、`S_ECSTASY_NAVI_COUNT`。
- 默认值来自 `[SYSTEM] SYS_DEF_*`；用户改动写入 `<save_dir>/system.cfg`，下次启动读取覆盖。
- 调试：`SIM_SYS=n` 打开指定页；`SIM_SYS_CLICK=x,y` 在 `SIM_SYS_CLICK_AT` 毫秒后模拟点击。
- 验证：第 2 页点击 `S_TEXTSPEED` 第 5 档 → `system.cfg` 写入 `TEXTSPEED=5`；第 3 页点击音量滑轨中点
  → `SOUND_VOLUME=50,90,80,80`；截图确认滑块位于轨道中点。


## 二十一、存档/读档槽界面与 FILEMACRO 分层CG (v1.4)

### 1. [FILEMACRO] 背景/事件CG 映射（关键渲染缺口）

- `_filemacro` 明文表把 `fm_xxx_xxxx=asset[/asset2/...]` 映射到 Cgrd/Dgrd/grd_2 中的分层图像
  （例：`fm_001_0001=001_00_00_0001`、`fm_003_0002=003_00_00_0001/003_00_00_0002`）。
- `grpimg.c` 新增 `load_file_macro()` 与 `ui_file_layers()`（1700 项表）；主程序背景切换：
  - `bg_available()` 判断普通 GRP 或 filemacro 分层是否可加载；
  - `draw_bg_named()` 对 `fm_` 背景按多层顺序叠加，各层按 `canvas(1280x720)` 的 `px/pt` 放置，
    支持淡入淡出 alpha；回退/读档都按同一路径绘制。
- 修复效果：此前 `G20/0x0000 BG "fm_..."` 找不到同名资产会保留旧背景或显示渐变默认底；
  现在事件 CG/H 场景分层 CG 正常显示（`fm_001_0001` 恢复为修女 CG，与存档摘要对应）。

### 2. 存档格式 v4

- `savedata.%03d` = `magic("MKSV") + u32 ver=4 + u64 unix时间戳 + str(摘要) + vm快照 + str(BGM) + u64 BGM位置`
- 摘要取当前对白（`角色名：文本`，UTF-8 安全截断 84 字节）或选项/脚本名；缩略图仍写 `savedata%03d.bmp`。
- 新增 `peek_slot()` 不反序列化即可读元数据；旧版/外来存档显示 `(unsupported save)` 并保留原文件不被破坏。

### 3. 读档/存档槽界面（[SAVE]/[LOAD] 配置驱动）

- `G40/0x0015` → 打开 LOAD 界面，`G40/0x0014` → 打开 SAVE 界面，`G40/0x0000` 退出。
- 布局全部读 `[SAVE]`/`[LOAD]`：
  - 底图 `sys_load_base` / `sys_save_base`；按钮图集 `sys_load_button` / `sys_save_button`（同图）
  - `*_BASE_POS`: x=88,y=139, 槽 544x90, 2列×5行, 行距103, 列距560（每页10槽，10页 → 槽位000..099）
  - `*_B_THUM_POS=19,9` + `*_SAVE_THUM_SIZE=128,72`：槽内缩略图位置/尺寸，读 `savedataNNN.bmp` 显示
  - `*_B_TEXT_POS=200,10,20`：摘要文本位置；下方显示保存时间 `YYYY/MM/DD HH:MM`
  - `*_PAGE_POS=318,72,...`：顶部1..10页按钮（宽60 步进66，源步进60，第2状态行高亮当前页）
  - `*_AUTO_POS=978,72`（オートセーブ → 槽 998）、`*_DEL_POS=1086,72`（データ削除）、`*_RETURN_POS=1110,653`
- 交互：
  - 鼠标点击槽位：LOAD 直接读档；SAVE 直接写入该槽并刷新列表/缩略图
  - 点击页签/自动/删除/返回；滚轮/PageUp/PageDown 翻页；方向键移动光标、Enter 确认、Delete 删除、ESC/右键关闭
  - 存档时缩略图来源改为打开 SAVE 界面时捕获的游戏画面（`g_sl_thumbsrc`），不会把菜单截进缩略图
- 调试：`SIM_SL_OPEN=1|2`、`SIM_SL_OPEN_AT`、`SIM_SL_CLICK=x,y`、`SIM_SL_CLICK_AT`。
- 验证：
  - 第0槽存档写入 `savedata.000`（摘要=「心地良い響きで自分の名を呼ぶ声に…」、时间、128x72 BMP）
  - LOAD 界面显示缩略图/摘要/时间，点击槽0恢复对白、背景 `fm_001_0001`（经 filemacro 渲染为修女CG）
  - 回归：`start` 开场冒烟与 QSAVE/QLOAD（v4，槽999+998）通过，截图差 <0.05%
- 限制：尚未做覆盖确认弹窗、原版 2MB 内存快照导入、自动存档槽 998 的定时自动触发；菜单内 `return`/按钮 hover 态用简化状态行。

## 二十二、调试版后台日志与 G20/0x006e 动画层 (v1.5)

### 1. 调试版改为后台日志（不绘制前台画面）

- `make` 同时生成 `lune`（release）与 `lune-debug`（`-DDEBUG_BUILD -g`）。
- 两版功能完全一致：debug 版不绘制任何 overlay / 十字线 / 点击圈，唯一区别是默认把日志写到 stderr。
  实测同一输入下 release 与 debug 截图逐像素一致（diff max = 0）；release 默认静默（0 行 stderr）。
- 日志类别：
  - `[vm ] 时间 脚本[ip] Gxx/op 摘要`：指令级脚本追踪（engine `vm_set_trace_cb` 回调；摘要含对白、资源名、
    等待时长、变量运算、音频名等）
  - `[in ]`：输入信号（KEY DOWN/UP、MOUSE 按键 DOWN/UP 带坐标、WHEEL）
  - `[clk]`：点击位置（编号、按键、坐标、时间）
  - `[ev ]`：脚本事件（EV_TEXT/CHOICE/MENU/WAIT + 脚本名/对白）
- 开关：`SIM_DEBUG=0` 关闭 debug 版日志；`SIM_DEBUG=1` 让 release 版也输出后台日志（可选）；
  `SIM_DEBUG_LOG=path` 写入日志文件（两版均可用）；`SIM_TRACE=1` 另打印 `[anim]`/`[cond]`/`[save]` 等引擎状态。
- 保留 `SIM_INPUT="move:x,y@ms;click:x,y@ms;rclick:x,y@ms;down:x,y@ms;up:x,y@ms;key:SPACE@ms;wheel:0,-1@ms;quit@ms"`
  输入注入（通过 SDL_PushEvent 走正常事件路径，两版一致），用于无头验证日志与 UI 交互。
- 文件：新增 `sdl3/debug.c/debug.h`（环形缓冲与日志输出）；`main.c` 记录输入/点击并驱动注入；
  `engine.c` 增加指令 trace 回调与 `vm_cur_ip/vm_cur_ins_count/vm_stack_script/vm_stack_ip`。

### 2. G20/0x006e 动画层

- 载荷：13 个 i16/u16 + 资源名（偏移 26）：
  `group, parts, x1, y1, x2, y2, sx1, sy1, sx2, sy2, p10, p11, p12, name`
  （反汇编 handler 0x429aad，并结合 0x4bd598 = 0.01、0x4bd3cc = 0.001 两个缩放系数）。
- 实现：
  - 动画对象按资源名管理（32 槽）；同名再次调用（如 N0_0100_014[256] 再次设置真矢）更新参数并重新计时。
  - 坐标/缩放：`fm_*` 角色图层沿用 0xcb 立绘画布公式 `center_x = 640 + x`、画布底 `1280 - y`、缩放 `sx/100`；
    非 `fm_*` 的 Agrd UI 资源（`Item_frame`、`Item_xx_0_2`、`use_chara_base_*`、`Sishokudo_*`）以自身
    canvas 中心对齐屏幕中心 `(640 + x, 360 + y)`，保留 `px/pt` 元数据放置。
  - 位移动画：`(x1,y1) -> (x2,y2)` 以 `P[12]` ms 线性插值（300ms 滑入/推开、1000~1500ms 下落/位移）；
    缩放 `(P6..9)/100` 以 `P[11]` ms 插值（四点通常相同 → 静态）。
  - 绘制顺序：背景 → FX → 0xcb 角色 → 0x6e 动画层 → 对白/菜单 UI。
  - 清除：`G20/0x0000` 背景切换清空全部动画层；`G20/0x00cb` 更换静态立绘列表时清除 `fm_*` 角色动画层
    （保留 UI 动画层）；`G20/0x00c8` 清空 0xcb 的静态立绘列表而保留 0x6e 动画层继续播放
    （依据 N0_0100_014：`[229][230]` 的 0x6e 之后 1ms 即执行 `[234]` 的 0xc8，随后 `[235]-[238]` 旁白
    描述两人动作，动画必须在旁白期间继续）；`vm_set_entry` 清空。
  - 快照：存档尾部（BGM 位置之后）追加动画层块，记录已过毫秒数；旧 v4 存档无该块按空列表读取，
    读档后动画按原进度继续。
- 验证：
  - `TakeItem01`：`Item_frame` 道具框显示正确；`Status00`：`Sishokudo_base` + `Sishokudo5/4/2/1/3`
    面板按脚本坐标排开。
  - `N0_0100_014`（SIM_AUTO=1 SIM_AUTO_MS=40 SIM_NOWAIT=1）：`[229]` 真矢(C01a) x 300→0、`[230]` 修女(C08g)
    x 0→-300（300ms）；8600/8680ms 截图显示修女在左、真矢在右同屏（旧 0xcb 静态立绘已被 0xc8 清除）；
    `[245]` 真矢从 y=700 下落、`[256]` 同名更新到 y=68 生效。
  - 旧 v4 存档（无动画层块）读档成功；debug 版日志正确输出 `[vm ]/ [in ]/ [clk]/ [ev ]`。
  - 回归：`start` 开场正常；release 与 debug 截图逐像素一致（diff max = 0）。
- 说明：`P[0]`(group)、`P[1]`(parts) 仅保存未参与布局；原始子部件生成与 `P[10]` 的确切用途未逐条还原
  （`P[10]=0` 的样本仍有位移，位移时长实测来自 `P[12]`）。

## 二十三、立绘槽位/垂直定位/清除时机修正 (v1.6)

对照 Lutris 原版截图与原版 exe 反汇编，修正三处与实机不一致的行为：

### 1. G20/0x00cb 立绘定位（0x42a099）

- exe 在 ebp+0x7a11a3 有 (x,y) 槽位表；0xcb 取 x 作为屏幕水平中心：
  count==2 时从条目 1 开始取（340、940），否则从条目 0 开始（单角色 640；
  3 角色为 640、340、940）。脚本字段 `name/vy/sx/sy` 中：
  - `vy` 是垂直偏移（不再是底部锚点），画布**中心 y = vy + canvas_h/2**
    （2048 高画布即 1024 + vy）
  - `sx/sy` 直接作为 X/Y 缩放
  - 画布左上角 = `(slot_x - cw*sx/2, vy + ch*(1-sy)/2)`
  - 非 `fm_` 的单层资源（如 Item_xx、capdata 等）同样用 canvas 尺寸与 px/pt 元数据套用该公式
- 实测校验（1280x720）：单角色 C07a(-241, .72) 画布中心 (640, 783)；
  两角色 C08c(-239, .70) 槽 x=340、C08b(-273, .69) 槽 x=940，与原版截图模板匹配
  误差 <1px。原实现把所有角色都画在 x=640 且用 `bottom=1280-vy`，导致多角色重叠、
  整体偏低。
- 支持槽位占位符：N4_0010_010 的 `,-,-,name` 等 `-` 项不再被跳过，仍占用槽位索引
  （主程序跳过空槽绘制），因此真实角色落到正确槽位。

### 2. 背景切换清除立绘（0x0000 / 0x0002 / 0x00c8 / 0x00cb）

- 反汇编 0x42831d：G20/0x0000 入口先 `call 0x41a990` 清空全部静态立绘槽位，再加载背景；
  G20/0x0002 跳转到 0x428325（跳过清理），即 CG 帧切换保留立绘列表。
  - 本实现 0x0000 现在清空 `g_char_n`（静止立绘列表）并清空动画层；0x0002 不清。
  - 修复 N0_0030_010 切到 `fm_003_0005/0006` 后残留的西园寺立绘叠在 CG 上的问题。
- G20/0x00c8（0x429d59）调用同一 0x41a990，仅清静态立绘；0x6e 动画层不随之清除
  （N0_0100_014 [229][230] 0x6e 后 1ms 即执行 [234] 0xc8，动画须继续播放）。
- G20/0x00cb 也不再清 `fm_*` 动画层（原猜测错误）。

### 3. G20/0x006e 动画层定位

- `fm_*` 动画层与 0xcb 同一套画布变换：`center_x = 640 + x`，
  画布顶 = `y + ch*(1-sy)/2`（原用 `bottom=1280-y` 偏低 60~90px）。
- 非 `fm_*` UI 层（Status00/TakeItem 等）画布高 720，公式等价于原中心定位，画面不变。

### 验证

- 双角色场景 N0_0100_010[123]：截图与 Lutris 原版同区域对比，角色位置/大小一致
  （/tmp/fix_two_cmp.png，角色区平均像素差 ~4.8）。
- CG 场景 N0_0030_010[102..108]：无残留立绘，CG 帧与原版一致（/tmp/fix_cg_cmp.png）。
- 回归：start 开场、N0_0100_014 0x6e 双人滑入/推开动画、N4_0010_010 占位槽位解析正常。

## 二十四、窗口图形样式切换 / 悬停菜单与工具栏弹出 / 存档界面渐变 (v2.0)

对照录像 /home/pda/Videos/2026-12-20_18-15-36.mp4 与原版 exe 函数，补齐以下界面行为：

### 1. G00/0x50 消息窗口图形样式（01/02 两套素材）

- exe 0x426881（G00/0x50 处理器，位于 G00 函数 0x426335 的跳转表）读取整型参数并调用
  `0x4206e0(style)`，同时写入 `[ebp+0x7a060b]`；样式号用于格式化 `sys_window_*%02d`
  系列资产（`0x4207f0` 分支）：`sys_window_base01/02`、`sys_window_button01/02`、
  `sys_window_menu_a01/02`、`sys_window_menu_b01/02`、`sys_click_wait01/02`。
- 启动时 `0x459540` 读取 `[MESSAGEWINDOW] MW_GRAPHIC_COUNT`，>1 时默认样式 1。
- 脚本 `90_00_n0` 在开场段使用 style 1（青色底栏），切到学园日常前 `G00/0050 2` 改为 style 2
  （粉紫/白底栏），`G00/0050 1` 再切回。
- 模拟器 engine.c 解析 G00/0x50 并存入 `g_win_style`（随快照 v5 保存/恢复）；main.c 的
  消息窗口底图、底栏按钮/花纹、点击提示全部按当前样式选择对应 `*01/*02` 资产。
  `SIM_WIN_STYLE=1|2` 可用于无头验证。

### 2. [MESSAGEWINDOW] 两组 TWB 悬停菜单（exe 0x422b70 / 0x422720）

- `TWM_WIDTH_01/HEIGHT_01=126,720` + TWB group=1：右侧竖排菜单，`TEXT_BUTTON_TYPE_01=3`
  将画布锚定在右下 (1280-126, 0)=(1154,0)。5 项来自 `sys_window_button%02d` 的 210x64 图块：
  SAVE/LOAD/SYSTEM2/TITLE/EXIT（源 x 步进 210，屏幕 y=173/256/339/422/505），底板
  `sys_window_menu_a%02d`（111x720 渐变 alpha 遮罩，place x=15）。
- `TWM_WIDTH_02/HEIGHT_02=1280,78` + TWB group=2：底部工具栏画布锚定底部 (0,642)；
  花纹分割线 `sys_window_menu_b%02d`（1280x78，place 201,0）与 Q.save…clear 按钮（y=192 行）
  同属该组。
- 悬停判定（0x422b70 每帧检查两个分组矩形 + 鼠标坐标）：
  - 鼠标进入右侧 126x720 区域 → 菜单立即显示；离开 → 200ms 线性淡出。
  - 鼠标进入底部 78px 区域 → 整个底栏分组（含中央 MENU 徽标、花纹分割线与按钮）**从屏幕
    下方整体滑上来**（200ms ease-out，偏移 78→0）；离开 → 立即隐藏。
  - 悬停菜单项使用按钮图集第 2 行（y+64）高亮（style 2 为粉色字）；按下为第 3 行。
- 点击 SAVE/LOAD 打开对应存档槽界面并关闭侧栏；SYSTEM2 打开系统菜单；TITLE 回标题；EXIT 退出。
- 如需调试触发可用 `SIM_INPUT="move:x,y@ms;click:x,y@ms"`。

### 3. 存档槽界面淡入淡出

- 录像实测：打开 LOAD/SAVE 界面为整体透明度渐显（约 350ms 线性，首帧可见 0.4~0.77）；
  关闭/返回为约 500ms 线性淡出（23.52→24.02 alpha 0→1）。
- slot_ui_open 启动 350ms 淡入；slot_ui_close 启动 500ms 淡出后再释放；读取/存档仍即时生效，
  界面在淡出期间继续显示。
- 使用 1280x720 离屏渲染目标先合成整页界面，再以整体 alpha 叠加到游戏画面，避免逐元素
  alpha 导致槽位缩略图/NO DATA/文字互相透出（内部重叠穿帮）。
- 存档缩略图延迟到打开存档界面后的首个绘制帧、在界面绘制前抓取，避免把侧栏/存档界面截进
  缩略图。
- 快照格式 v5：vm_serialize/deserialize 增加 `g_win_style` 字段。

### 验证

- 侧栏（style 1/2）：hover 右侧显示完整 SAVE/LOAD/SYSTEM/TITLE/END，style 2 下悬停 LOAD
  显示粉色高亮与圆点标记；点击 SAVE 打开存档界面并淡入（/tmp/side2.png、/tmp/side_save2_mid.png）。
- 底栏升起：鼠标进入底部后约 50ms 截图仅露出花纹/MENU 上半段、按钮尚在屏外，200ms 后完整
  显示（/tmp/bar2_mid.png、/tmp/bar2_full.png，style 2 粉紫主题）。
- 存档界面：淡入中间帧为整体半透明且内部元素不穿帮（/tmp/sl_mid2.png）；ESC 关闭 500ms 淡出
  （/tmp/sl_close2.png）；缩略图 128x72 正确记录场景且不含菜单。
- 回归：QSAVE/QLOAD v5 正常，style 2 随存档恢复到新进程（/tmp/q5b.png）。
