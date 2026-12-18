# AGENTS.md — KhiCAS@ESP32-S3 工程手册

> **唯一引擎方案：KhiCAS / giac**（KhiCAS 外壳 `ti-ce-main` + giac 内核 `giac-port` + `ce_port` + `ce_ui` + `lodepng`）。
> Eigenmath 方案已归档到 `archive/eigenmath/`，不再参与构建与维护。
> 使用教程见 `教程.md`；移植排错见 `docs/research/giac-port-audit.md`；加速见 `docs/research/esp32-speed-optimization.md`；文档索引 `docs/README.md`。
> v0.2 的 WiFi/Web 计算器已整体归档到 `archive/wifi-web/`（WiFi 发射脉冲导致背光闪烁）；v0.2 UI 快照在 `archive/ui-v0.2/`。

## 0. 现状速览

| 项 | 状态 |
|---|---|
| 固件 | `firmware/`（ESP-IDF v6.1.1，`calc.bin` 0x38cd20 ≈3.72 MB，OTA 双 4.5 MB 槽 `ota_0/ota_1`（`ota_1` 备用，余量 21%）+ storage 6.9 MB；已放宽 XLIGHT 并恢复完整词法表；含 `ce_ui` KhiCAS Studio：启动器/文件/示例/参考/设置/主题/系统/帮助与 splash，KhiCAS 菜单/底部栏主题化） |
| 目标板 | ESP32-S3 N16R8（16 MB QIO Flash@80M + 8 MB Octal PSRAM@80M，240 MHz）；原生 USB = COM3（303A:1001） |
| 屏幕 | 2.8 寸 320×240 横屏 ST7789，SPI2 **80 MHz**（移除 WiFi 后 80 MHz 稳定，40 MHz 可在 `menuconfig` → KhiCAS CE Port → LCD SPI MHz 调低），16 行双缓冲带 + 8 位调色板主题变换 + GPIO 背光开关（无 PWM 调光）；SCL12 / SDA11 / CS10 / DC9 / RES14 / BLK13 |
| 输入 | 串口键盘（实体键矩阵未做）；UART0 2 Mbps；`Ctrl-]`(0x1d) 截屏；`0x1f`+8 字节设置时间；Studio 启动器方向键/Enter/F1–F5 导航 |
| 串口协议 | `#KPNG 320 240 <bytes>`+base64+`#KPNGEND` 截屏；`#KRES\t<expr>\t<result>\n`；`0x1c` 线性 / `0x1e` 2D |
| 验证 | `tools/verify_khicas.py` **本地 106/106**（默认 A CAS 71 + B UI 16 + M 数学/多行输入 5 + S Studio 8 + C 上位机助手 6，2026-12-19 最终固件在板实测 193.5 s）；`--all` 加 D AnySearch 联网 1 项共 107 项；`tools/bench_khicas.py` 30/30（`logs/bench_khicas.json`）；Studio 11 个示例与 `@@` Python-compat 脚本另行人工实测 |
| 性能（实测，2026-12-19 最终固件，WiFi 已移除） | `2+2` 10.1 ms · `evalf(pi)` 20.0 ms · `evalf(sin(1))` 20.0 ms · `gcd` 20.0 ms · `isprime` 51.1 ms · `expand^30` 80.0 ms · `expand^50` 112.1 ms · `integrate(sqrt(1-x^2),x,-1,1)` 209.1 ms · 截屏 0.197–0.210 s（单次运行波动约 ±5–10 ms） |
| 待办 | 实体键盘矩阵接线；`khicas_helper.py` 真实窗口交互实测；11 个示例逐条冒烟并入 `verify_khicas.py`；上游 `quater.cc`（四元数）等可选模块移植评估 |

## 1. 目录结构

```
firmware/
├─ main/app_main.c            # NVS → ce_screen→ce_fs→ce_input→ce_time→ce_ui→khicas_init(预留32KB栈)→splash→launcher↔KhiCAS 循环
├─ components/
│  ├─ khicas/                 # khicas_glue.cc / khicas_stubs.cc / shim/（giac 桥接头 + prelude）/ CMakeLists
│  ├─ ce_port/                # CE OS 层：ce_screen.c(ST7789 80MHz+DMA+PNG+快照/主题钩子)、ce_input.c、ce_fs.c、ce_time.c、ce_misc.c；Kconfig.projbuild
│  ├─ ce_ui/                  # Studio：启动器/文件/示例/参考/设置/主题/系统/帮助、splash、状态栏 overlay（ce_ui.c + ce_apps.c + ce_examples.c + ce_font7x13.h）
│  └─ lodepng/                # kpng_wrap.cc：8-bit 调色板 PNG 编码（源在 lodepng-master/）
├─ sdkconfig / sdkconfig.defaults   # 80M Flash/PSRAM、240 MHz、堆投毒关闭、ICache 32K/DCache 64K
└─ partitions.csv             # nvs 24K + phy 4K + otadata 8K + ota_0 4.5MB + storage 6.9MB + ota_1 4.5MB（ota_1 备用）
ti-ce-main/                   # KhiCAS 外壳（已打补丁）＋ src/tommath
giac-port/                    # giac 内核工作副本（已打补丁）；giac-ref/ 为未改动的上游参考
lodepng-master/               # lodepng 上游源码
patches/                      # 上游改动的幂等补丁 _p2.._p32、_p36.._p38（python patches/_pNN.py，从工程根运行；_p31 刷盘、_p32/_p36 底部栏与线性提示、_p37 菜单主题化、_p38 图形视口避让底栏；_p33.._p35 已撤回）
run_helper.bat                # 一键启动 tools/khicas_helper.py（TI-84 Plus CE 键盘 + 串口 + 截屏 + AnySearch）
tools/                        # khicas_link.py（含 0x1f 对时）/ khicas_helper.py / verify_khicas.py / bench_khicas.py / gen_ui_font.py
                              # build_khicas_esp32.sh（单文件体积探测）；build_giac_{host,esp32}.sh + giac-host/
logs/                         # 只保留交付物：verify_report.json、verify/*.png、bench_khicas.json、probe_extra.json、ui_*.png（Studio 截图）
docs/                         # README.md、research/giac-port-audit.md、research/esp32-speed-optimization.md
archive/eigenmath/            # 已弃用的 Eigenmath 方案（源码/host/sim/旧文档，见其 README.md）
archive/ui-v0.2/              # v0.2 启动器/设置/Web 版 UI 源码快照
archive/wifi-web/             # v0.2 SoftAP/HTTP/WS/OTA 完整源码与文档（因 WiFi 背光闪烁下架，含恢复步骤）
```

## 2. 环境与命令

```bash
source /c/Espressif/tools/esp-idf-env.sh   # 必须先 source；用 idf，不要用 idf.py
cd firmware && idf build && idf -p COM3 flash
python tools/verify_khicas.py --port COM3
python tools/verify_khicas.py --port COM3 --all   # 含 D 组 AnySearch 联网
python tools/bench_khicas.py --port COM3 --out logs/bench_khicas.json
```

- 全量构建约 90 s，增量 10–20 s；改 `khicas`/`ce_ui` 触发 LTO 链接约 2–3 分钟（ninja 并行）。修改源码/CMake 后必要时 `touch`（ninja 按时间戳判断）。
- shell：`C:\msys64\usr\bin\bash.exe`；工具链 `xtensa-esp32s3-elf-gcc 15.2.0`；上位机 `pip install pyserial pillow`。
- 改 `giac-port/`、`ti-ce-main/` 按约定写进 `patches/_pNN.py` 并重放（幂等）。

## 3. 关键坑（KhiCAS 移植，务必先看）

### 3.1 eZ80 假设（ESP32 上会崩/算错）

1. **24 位指针掩码**：`gen.h` 的 `& 0x7fffff` 会截断函数指针（崩溃 `EXCVADDR=0x00295150`）；`operator==` 同。已改为对齐掩码。
2. **quoted 标志占用 bit23**：`kunary.cc`/`kglobal.cc` 原用 `& 0x800000` 标记 `'sin'`，32 位指针里是地址位；改成 bit0。
3. **`sizeof("-8388608")` 当缓冲区**：eZ80 int 24 位=10 B，ESP32 int 32 位要 12 B → `boot_sprintf` 写穿栈。已改 8 处为 24/48。
4. **不能直接调 `main1()`**：`main()` 还会做 `sdk_init()`、`mp_stack_ctrl_init()`、把 `tab11/tab15/tab16/tab36` 指到字形缓存；漏掉会让 `kgen.cc` 的 `deletefast()` 把池对象 `free()`，堆立刻损坏。`khicas_glue.cc` 已照抄这三步。
5. **四个字形缓存必须连续**（`lcd_Ram+320*240` 起，256×(11+16+15+36)=19 968 B，一次分配）；不要 `WITH_LCDMALLOC`，否则 deletefast 按区间判断归属会错。
6. **`DOUBLEVAL` 必须开**：否则 8 B gen 的 `type` 盖住 double 尾数（`evalf(pi)`=3.12548）。开启后 `sizeof(gen)` 8→16（Xtensa `alignof(double)=8`），所有手写别名（`alias_gen`/`alias_ref_symbolic`/`alias_ref_vecteur`/`charptr_gen_unary`）必须同步。
7. **`new_ref_vecteur()` 用 placement new**：旧 uSTL 4 字初始化写穿 16 B 池槽，导致 `x^3/3` 打印时 `LoadProhibited`（`patches/_p17.py`）；ALLOCSMALL 回退走 PSRAM。
8. **词法表已恢复完整**：`_p25.py` 从 `giac-ref` 基础表 + `static_lexer_full.h/_ .h` 生成过滤后的 `static_lexer.h/-_.h`（按当前编译宏求值 `#if`、只保留 `at_*` 有**活动定义**的条目，排除绘图/IO/UI），当前 **714 命令**（含 `expand`、统计、`erf/Psi/Zeta`、`laplace/ztrans`、`svd`、`fft` 等）；改编译宏后需重跑 `patches/_p25.py`。
9. **XLIGHT 裁剪在 ESP32 上放宽**：`_p24.py` 把 19 个文件的 `#ifdef XLIGHT` 改为 `#if defined(XLIGHT) && !defined(ESP32_PORT)`（`#ifndef` 反之），保留 `kplot.cc`/`khelp.cc`/`kprog.cc` 的 python/help/tilocal 及 `kmisc.cc` 两处绘图守卫（与 `console.h::draw_arc` 冲突）；CMake 额外定义 `RELEASE WITH_SHEET`（解锁 `kintgab.cc` 定积分/求和引擎、`ztrans/invztrans/residue/singular`、统计与电子表格），`khicas_stubs.cc` 不再桩实现 `sheetptr/iscell/makespreadsheetmatrice/extractmatricefromsheet`，`kdisplay.cc` 的 `save_sheet_to` 改 `.c_str()`；`kglobal.cc` 的 `LIST_SIZE_LIMIT` 在 ESP32 从 800 提到 10000（`sum(k,k,1,1000)` 不再 `Invalid dimension`）。

### 3.2 键盘 / 串口

10. **串口键直接送 `KEY_*` 码**（`ce_input_key()`），不要再塞扫描码队列，否则每个字符输入两遍。
11. **`getkey()` 的按键检查放内层循环**：外层循环内层要跑 `joff=10000`（100 s）才回来，splash 屏会像"没反应"。
12. **线性模式不弹 2D 结果编辑器**：`mi_hist2d=false` 时 `mi_hist_shows()` 必须返回 true，否则符号结果重复打印+跳行（`_p23.py`）。
13. **去掉 `getkey()` 键到达处的 `sync_screen()`**：CE 上是空操作，本移植是一次全屏 SPI（~42 ms），每键多一帧（`_p22.py`）。
14. **串口注意**：按键/字符逐字节间隔 0.05 s；打开串口前把 DTR/RTS 拉低否则复位；`eval()` 结果后补一次"收尾回车"；`0x1c` 切线性模式（否则默认 2D 模板按所见即所得排版：直接键入 `1/2+1/3` 时 `+1/3` 落在分母内，结果是 `3/7`；需要 `5/6` 应先按右方向键离开分母，自动化线性测试仍应先发 `0x1c`）。`0x1f` 后跟 8 字节小端 Unix 时间由 `ce_input` 消费并写入 NVS（`KhiCasLink.reset()` 自动同步）。
15. **闲置熄屏/唤醒**：`getkey()` 在 `j==joff`（约 100 s 无键）时 `boot_TurnOff()` 只关背光；ESP32 无 ON 键（`kb_On=0`），`boot_TurnOn()` 永不执行 → 看起来"息屏后打字也不亮"。`ce_input.c` 在任意串口字节/矩阵键到达时调 `ce_screen_wake()`（`ce_screen.c` 维护 `s_backlight_on`）重新点亮背光，按键本身照常生效。

### 3.3 显示与性能

16. **`esp_lcd_panel_draw_bitmap()` 颜色 DMA 异步**：`blit_rows()` 的 `s_band` 必须双缓冲交替（`s_band_sel ^= 1`），否则下一带展开覆盖 DMA 仍在读的缓冲 → 物理屏整带重影/跳行。
17. **内存布局**：`s_vram`（含字形池尾）/`s_band`/`s_pal` 优先内部 SRAM（失败回退 PSRAM）；PSRAM 影子帧 `s_shadow` + 16 行带 `memcmp` 脏带刷新；`alloc_hot()` 让 ≤4 KB 对象优先内部 SRAM（保留 64 KB 内部堆余量）。
18. **发布配置**：`HEAP_POISONING_DISABLED`；`khicas` 组件 `-O3 -fomit-frame-pointer -fno-strict-aliasing -flto`；ICache 32 KB / DCache 64 KB；`MP_31BIT`。
19. **回退项**：Flash 120 MHz（Octal PSRAM 80M 与 Flash 120M 不兼容，IDF 断言失败）；`MP_16BIT`（无收益）；float32 快路径（无收益）。
20. **截屏提速**：lodepng `windowsize=256 / nicematch=32 / lazymatching=0`；UART0 波特率 2 Mbps（原 115200 拖慢每帧 ~0.45 s）。
21. **构建**：`idf` 是 shell 函数（`idf.py` 会被 bash 当脚本执行）；`-Werror` 比主机严（如 `-Wstringop-truncation` 用 `snprintf`）。
22. **截屏与 UI 重绘**：`ce_screen_dump()` 在锁内快照 vram+调色板、锁外编码（串口 `keys` 任务栈需 8192 字节否则截屏栈溢出）；`ce_screen_snapshot()/snapshot_row()` 以及 `ce_screen_flush()` 都会调用顶部状态栏 overlay（KhiCAS 关闭菜单等情形会重画自己的黑色 top bar 但只刷新下半部分，不补 overlay 会让串口截屏出现旧黑条）；`ce_screen_flush()` 按 16 行带 `memcmp` 脏刷新。所有整屏 UI 页面（home/files/examples/reference/settings/themes/system/help/file_view/modal）绘制前必须 `ui_fill_rect(0,0,UI_W,UI_H,C_BG)` 清屏，否则 splash/上一页残影会叠在新页上（2026-12-18 已修）。
23. **GCC 15.2 LTO ICE**：`-flto` 下曾复现 `kseries.cc` 的 `stable_sort` 模板在 IRA pass 段错误（`__merge_sort_with_buffer.isra`），CMake 里只给该文件加 `-fno-ipa-sra` 规避（保留其余 LTO）；其它文件偶发 ICE（已见 `ksubst.cc:has_op_list`、`klin.cc:contains`），重跑 `idf build` 即可通过。

### 3.4 Studio 界面、脚本与已归档的 Web

24. **内存与启动顺序**：ST7789 的 vram（含字形池尾约 94.5 KB）与 16 行双缓冲带占内部 SRAM；移除 WiFi 后启动日志 internal free 约 159 KB，`khicas_init()` 在 `ce_ui_init()` 后、splash 前先预留 32 KB 内部任务栈（阻塞在二值信号量，`khicas_start()`/`khicas_start_script()` 只唤醒），KhiCAS 运行时内部约 112 KB。不要把 KhiCAS 任务栈改到 PSRAM 或等到启动后创建。`_p26.py` 去掉 `restore_session()` 的 "Press any key" 欢迎屏阻塞（启动器 Enter 已是进入手势，自动验证只发一次 Enter）。
25. **Studio 启动器**：`ce_ui.c` 负责 home（8 宫格 Calculator/Files/Examples/Reference/Settings/Themes/System/Help，F1 Calc、F2 Files、F3 Examples、F4 Reference、F5 Settings）、splash（品牌/时钟/进度）、全局状态栏 overlay（仅 KhiCAS active 时画顶部 `CE_STATUS_BAR_ROWS` = 20 px，避免遮住启动器自己的顶栏；`ce_screen` 的 flush/snapshot 同样按 20 行补画）、主题变换与设置；`ce_apps.c` 实现 Files/Examples/Reference/Settings/Themes/System/Help/文件查看/日期时间/删除确认/分页；`ce_examples.c` 定义 11 个示例（quad/deriv/integ/matrix/stats/plot/limit/seq/prime 为 .xw，pylist/pyvars 为 .py）并在首次启动安装到 `/storage`。主题 `TI-84 CE`（默认，米白底/深蓝黑）、`Midnight`（深色）、`High contrast`；调色板变换必须保留纯绿像素以通过 `plot(sin(x))` 曲线检测。设置（主题/休眠/日期时间/状态栏/24h时钟/恢复示例）持久化到 NVS。界面改进：Files 头部显示 `选中/总数 + 剩余空间` 并带滚动条，Examples/Reference 列表带滚动条与 `sel/count`；Reference 12 个常量可滚动查看，详情页 F1/Enter 把示例写成 `/storage/refdemo.*` 并交给 KhiCAS 运行；分页器软键显示 PgUp/PgDn；所有 Studio 页面用 `ui_wait_key_clock(1000)`，无按键且分钟未变时跳过重绘（仅秒表 System 页每秒刷新）；字体 `ce_font7x13.h` 用 `tools/gen_ui_font.py` 的 CUSTOM 点阵覆盖括号、方括号、花括号、斜杠与反斜杠。
26. **按键与文本控件**：`ce_input_key()` 空队列返回 **-1**（不是 0），因为 `KEY_CTRL_LEFT == 0`；`ce_input.c` 只在 `key < 0` 时丢弃（`_p28.py` 同步修 KhiCAS `getkey()` 判断 `pk>=0`）。`ui_wait_key()` 返回空键时也要用 `< 0` 判断。帮助/文件/参考采用 42 列按词换行、PgUp/PgDn 翻页；对话框先清屏再画，取消日期时间编辑不得改时钟；启动器记忆上次选中的应用和主题。
27. **KhiCAS 脚本执行（_p27/_p29/_p30）**：启动器 Examples 的 `ce_ui_take_launch_script()` 把 `/storage` 路径交给 `khicas_start_script()`；`run_script()` 逐行读脚本，跳过空行与 `#`/`//` 注释，`.py` 每行前加 `@@`（giac Python-compat 模式，例如 `@@a=2`、`@@[i*i for i in range(5)]`）后调用 `do_run(line)`。`_p30.py` 在 `ce_khicas_boot_script()` 返回真后执行 `Console_Disp(1); sync_screen();`，否则结果只写入历史但不立即重绘。MicroPython 运行时未链接（相关符号仅为桩），`.py` 示例是按行执行的 giac Python 兼容语法，不是 MicroPython。
28. **AppVar/脚本终止符**：`ce_fs.c` 的 `ce_alloc_slot()` 多分配 1 字节并置 `v->var->data[size]=0`，`os_GetAppVarData()` 读取后也补 0；示例安装的 AppVar 数据本身不含尾零，而 KhiCAS `read_file()` 会读取 `data[size]`，缺少哨兵会把内存垃圾当成多一行（典型症状 `#KRES f f`）。
29. **显示频率与背光**：WiFi 移除后 ST7789 SPI 重新使用 **80 MHz**（此前 80 MHz 闪烁被归因于信号完整性，实际根因是 WiFi 发射脉冲导致整屏背光闪烁；40 MHz 可在 `menuconfig` → KhiCAS CE Port → LCD SPI MHz 调低）。`CONFIG_CE_LCD_BAND_ROWS` 默认 16（32 行会多占约 20 KB 内部 RAM）；背光只有 GPIO13 开关，`ce_port` 不再依赖 `esp_driver_ledc`，ELF 中无 LEDC 符号；`ui_wait_key()` 休眠熄屏一次性（`s_ui_blanked`），`ce_input.c` 只在真实按键/控制字节上唤醒并给 UART0 RX(GPIO44) 开内部上拉。
30. **WiFi/Web 归档**：`ce_web`、Web 键盘/OTA、`test_web_calc.py`、`build_web_assets.py`、`docs/web-calculator.md` 全部移至 `archive/wifi-web/`（README 含恢复步骤）；`firmware/main/CMakeLists.txt` 不再 REQUIRES `ce_web`，启动日志无 WiFi/httpd。保留双 OTA 分区表（`ota_1` 备用）与 storage 起始 `0x4A0000`（v0.2 起，旧固件文件不保留）。
31. **会话持久化与缓存（2026-12-19 修复）**：`ce_fs.c` 的 AppVar 缓存改为 LRU（`stamp`/`s_use_seq`）；KhiCAS 正常退出（QUIT）后 `app_main` 先 `ce_fs_flush_all()` 再回启动器；KhiCAS 每条命令前的 `session.xw` 自动快照只进缓存（避免每算一次写 Flash ~500 ms），而显式保存（`=>`、File 菜单保存、退出）与脚本保存经 `_p31.py` 在 `save()`/`save_script()` 末尾刷盘，因此 `=>` 后立即复位也不会丢会话。`ce_fs_forget()` 在恢复示例、Files 删除、写入 `refdemo` 前使缓存失效；`ce_examples_install()` 写文件前也调用它。`tools/khicas_link.py::reset()` 改用 esptool 的 USB-Serial-JTAG 硬复位序列（Windows `usbser.sys` 只在 RTS 变化时下发控制线，且需补写 DTR；旧裸 RTS 脉冲实测仅 1/4 成功）。
32. **底部软键栏、菜单主题化、图形视口与 2D 数学输入（2026-12-19）**：`_p32.py` 把 `LINE_DISP_MAX` 从 14 降到 13，`os_draw_string_small()` 在 `y==C58 && bg==COLOR_SELECTED` 时改由 `ce_port_khicas_menubar()` 转发（`ce_port` 只保存钩子，`ce_ui` 注册）；`ce_ui.c` 在 y=220..239 画 20 px 主题化底部栏（`C_FG` 底、纯蓝 CE 索引 3 顶线与 `1..5` 键号、`C_BG` 标签、3 px 分隔线；2D 编辑器第五键为 `Eval`），并把标签缓存进 `overlay_hook` 以便清屏/截屏后自动重绘；`_p36.py` 把标签改为 `Algebra/Calculus/Plot/Chars/File/Eval`。2D 编辑器线性提示上移到 `MIE_Y1=C58-10`、`MIE_TXT=C58-7`、`MIE_BOT=C58+6`。**2D 数学输入保持上游所见即所得语义**（`_p33.._p35` 已撤回）：直接键入 `1/2+1/3` 时 `+1/3` 进入分母得到 `3/7`；按右方向键离开分母后 `1/2→right +1/3`=5/6、`1/2→right *3`=3/2、`1/2→right /3`=1/6。KhiCAS 菜单也走主题钩子：`_p37.py` 给 `menufr.cc` 增加 `KHICAS_MENU_BOTTOM=220`、`KHICAS_MENU_ROW_H=17`，File 菜单可见 11 行并可滚动，面板/行/滚动条由 `ce_ui.c` 的 `khicas_menu_panel/row/scrollbar` 绘制（圆角边框、蓝色标题线与键号、选中行反色、复选框/分隔线）；`ce_port` 转发对应钩子。`_p38.py` 在 `giac-port/kdisplay.cc` 定义 `KHICAS_PLOT_HEIGHT (LCD_HEIGHT_PX - STATUS_AREA_PX - 20)` = 202，`Graph2d::draw/autoscale/orthonormalize/update/tracemode_set/init_tracemode` 与 `fltk_draw` 的 `myw` 全部改用该高度，曲线、x 轴刻度/标签与 y 轴标签完整落在 y=18..219（20 px 底栏不再遮挡 plot 内容）。`verify_khicas.py` 的 **M 组 5 项**改为模拟真实按键（直接嵌套 3/7、right 后 5/6、right 乘除、`2^10`、矩阵多行历史），B 组增加 **F5 菜单主题化与滚动(不遮底栏)** 1 项（检查选中行完整位于 y<=209、底栏 y=220..239 不变），plot 项增加底部标签绿像素>50、底栏区域无纯绿、底栏像素不变检查；A 组结果比较增加顶层和/积交换等价归一化（giac 返回顺序偶有变化）。

## 4. 已知限制

- `evalf(pi,20)` 不支持高精度；`quaternion(...)` 仍未求值（上游 `quater.cc` 依赖新版 `gen_user`/char2 API，未移植）；`igamma(1,2)` 仍原样返回；`svl` 未启用（SVD 用 `svd(M)` 或 `svd(M,-2)` 取奇异值）。
- `log()` 是自然对数（`log10` 为常用对数）；`mod/rem` 不可靠，用 `irem()`；OPTN/MENU 键无响应。
- 已恢复：`integrate(exp(-x^2),x)`=`1/2*sqrt(pi)*erf(x)`、`integrate(exp(-x^2),x,-inf,inf)`=`sqrt(pi)`；统计命令（`mean/median/stddev/stdDev/variance/covariance/correlation/quartile1/3/quartiles`）；`sum(k,k,1,1000)`=`500500`（列表/求和在区间差 <10000 可用）；`erf/evalf(erf(1))`、`Psi/Zeta/polygamma`、`normal_cdf/normal_icdf`、`laplace/ztrans/residue/singular`、`gramschmidt/linspace/fft/qr/cholesky/hessenberg/svd(M,-2)/arclen` 等。
- 配置里 "2D history" 出厂默认开；2D 分式模板为所见即所得（分式后直接输入 `+ - * /` 仍留在分母内，按右方向键离开分母；见 §3.4 第 32 条）；串口线性输入仍可先发 `0x1c`。
- WiFi/Web 计算器已在 v0.3 归档（`archive/wifi-web/`）：WiFi 发包瞬间电流脉冲让背光整体闪烁，移除 WiFi 后 80 MHz 屏稳定；需要网络功能可按归档 README 恢复（需解决供电/背光滤波）。
- MicroPython 未集成：`/storage/*.py` 示例通过 giac 的逐行 `@@` Python-compat 语法执行（列表推导、`**` 等可用），不支持 `import`/模块/MicroPython 标准库。

## 5. 验收基线

- 改动后必跑：`python tools/verify_khicas.py --port COM3` 本地 A,B,M,S,C 组必须 **106/106**（D 组 AnySearch 联网 1 项另用 `--all` 验证，合计 107 项）；性能改动加跑 `bench_khicas.py` 并记录 `logs/bench_khicas.json`；UI/固件改动另做 Studio 截图（`logs/verify/ui_studio_*.png`）与 11 个示例冒烟。
- 当前实测（2026-12-19，最终固件 0x38cd20；`logs/verify_report.json`、`logs/bench_khicas.json`）：本地 verify **106/106，193.5 s**；bench **30/30**：`2+2` 10.1 ms、`evalf(pi)` 20.0 ms、`evalf(sin(1))` 20.0 ms、`gcd` 20.0 ms、`isprime` 51.1 ms、`expand^30` 80.0 ms、`expand^50` 112.1 ms、`integrate sqrt` 定积分 209.1 ms、截屏 0.197–0.210 s。移除 WiFi 后内部 SRAM 恢复，KhiCAS 任务栈、Splash/Studio 启动器、主题化底部栏、KhiCAS 菜单与图形视口避让均已计入，性能保持在 2026-12-17 优化基线水平。当前镜像 `0x38cd20`（3,722,528 B，4.5 MB OTA 槽余量 0xf32e0 ≈21%）。
- 历史基线（2026-12-19 上一版，固件 0x38c470）：本地 verify 105/105，184.2 s；bench `2+2` 10.4 ms、`evalf(pi)` 22.1 ms、`evalf(sin(1))` 20.5 ms、`gcd` 21.0 ms、`isprime` 55.9 ms、`expand^30` 72.7 ms、`expand^50` 127.8 ms、`integrate sqrt` 216.3 ms、截屏 0.198–0.201 s。
- 历史基线（2026-12-19 上一版，固件 0x38c1b0）：本地 verify 100/100，162.4 s；bench `2+2` 18.3 ms、`evalf(pi)` 10.0 ms、`evalf(sin(1))` 15.3 ms、`gcd` 16.4 ms、`isprime` 52.1 ms、`expand^30` 77.4 ms、`expand^50` 103.6 ms、`integrate sqrt` 209.3 ms、截屏 0.200–0.215 s。
- 历史基线（2026-12-18，v0.3 初版，固件 0x38bbd0）：本地 verify 92/92，143.1 s；bench `2+2` 11.1 ms、`evalf(pi)` 20.0 ms、`evalf(sin(1))` 10.3 ms、`gcd` 17.3 ms、`isprime` 40.0 ms、`expand^30` 79.9 ms、`expand^50` 119.9 ms、`integrate sqrt` 216.7 ms、截屏 0.200–0.207 s。
- 历史基线（2026-12-17，无 Web/启动器，优化后）：`2+2` 111→11.9 ms、`evalf(sin(1))` 311→21 ms、`gcd` 523→11.8 ms、`isprime` 587→42.8 ms、`expand^30` 608→76 ms、`expand^50` 694→~110 ms、`integrate sqrt` 定积分 1250→354.8→210 ms（放宽后走 `intgab` 引擎）、截屏 804→205 ms、verify 180→138.4 s（当时含 AnySearch 共 93/93）。
- 历史综合记录：`docs/research/giac-port-audit.md`（§9 上板实录）；Eigenmath 归档说明：`archive/eigenmath/README.md`。
