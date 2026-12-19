# AGENTS.md — KhiCAS@ESP32-S3 工程手册

> **唯一引擎方案：KhiCAS / giac**（KhiCAS 外壳 `ti-ce-main` + giac 内核 `giac-port` + `ce_port` + `ce_ui` + `lodepng`）。
> Eigenmath 方案已归档到 `archive/eigenmath/`，不再参与构建与维护。
> 使用教程见 `教程.md`；移植排错见 `docs/research/giac-port-audit.md`；加速见 `docs/research/esp32-speed-optimization.md`；文档索引 `docs/README.md`。
> v0.2 的 WiFi/Web 计算器已整体归档到 `archive/wifi-web/`（WiFi 发射脉冲导致背光闪烁）；v0.2 UI 快照在 `archive/ui-v0.2/`。

## 0. 现状速览

| 项 | 状态 |
|---|---|
| 固件 | `firmware/`（ESP-IDF v6.1.1，`calc.bin` 0x3c86f0 ≈3.97 MB，OTA 双 5 MiB 槽 `ota_0/ota_1`（`ota_1` 备用，余量 24%）+ storage 5.875 MiB（FAT，约 6.16 MB）；已放宽 XLIGHT 并恢复完整词法表；含 `ce_ui` KhiCAS Studio：启动器/文件/示例/参考/设置/主题/系统/帮助与 splash，KhiCAS 菜单/底部栏主题化，以及 3D 高度场/参数/隐式/等高线绘图与 PNG 导出） |
| 目标板 | ESP32-S3 N16R8（16 MB QIO Flash@80M + 8 MB Octal PSRAM@80M，240 MHz）；原生 USB = COM3（303A:1001） |
| 屏幕 | 2.8 寸 320×240 横屏 ST7789，SPI2 **80 MHz**（移除 WiFi 后 80 MHz 稳定，40 MHz 可在 `menuconfig` → KhiCAS CE Port → LCD SPI MHz 调低），16 行双缓冲带 + 8 位调色板主题变换 + GPIO 背光开关（无 PWM 调光）；SCL12 / SDA11 / CS10 / DC9 / RES14 / BLK13 |
| 输入 | 串口键盘（实体键矩阵未做）；UART0 2 Mbps；`Ctrl-]`(0x1d) 截屏；`0x1f`+8 字节设置时间；Studio 启动器方向键/Enter/F1–F5 导航 |
| 串口协议 | `#KPNG 320 240 <bytes>`+base64+`#KPNGEND` 截屏；`#KRES\t<expr>\t<result>\n`；`0x1c` 线性 / `0x1e` 2D |
| 验证 | `tools/verify_khicas.py` **本地 251/251**（默认 A CAS 210 + B UI 22 + M 数学/多行输入 5 + S Studio 8 + C 上位机助手 6，2026-12-20 最终固件在板实测 430.4 s）；`--all` 加 D AnySearch 联网 1 项共 252 项；`tools/bench_khicas.py` 30/30（`logs/bench_khicas.json`）；Studio 11 个示例与 `@@` Python-compat 脚本另行人工实测 |
| 性能（实测，2026-12-20 最终固件，WiFi 已移除） | `2+2` 15.7 ms · `evalf(pi)` 16.3 ms · `evalf(sin(1))` 31.3 ms · `gcd` 28.1 ms · `isprime` 52.7 ms · `expand^30` 72.0 ms · `expand^50` 118.0 ms · `integrate(sqrt(1-x^2),x,-1,1)` 212.9 ms · 截屏 0.196–0.203 s（单次运行波动约 ±5–10 ms） |
| 待办 | 实体键盘矩阵接线；`khicas_helper.py` 真实窗口交互实测；11 个示例逐条冒烟并入 `verify_khicas.py`；p46 已加入参数曲面/隐式等值面/等高线与 PNG 导出（见 §3.4 第 34 条与 §9.20）；下一步见 `docs/research/cas-comparison-2026-12-20.md`：2D 隐式/参数/极坐标/不等式绘图、3D 填色等高线/色标/刻度/CSV-OBJ 导出、ODE 方向场可视化、复数/非整数阶 Airy/Bessel 与高精度特殊函数 |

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
└─ partitions.csv             # nvs 24K + phy 4K + otadata 8K + ota_0 5MiB + ota_1 5MiB + storage 5.875MiB（FAT，偏移 0xA20000）
ti-ce-main/                   # KhiCAS 外壳（已打补丁）＋ src/tommath
giac-port/                    # giac 内核工作副本（已打补丁）；giac-ref/ 为未改动的上游参考
lodepng-master/               # lodepng 上游源码
patches/                      # 上游改动的幂等补丁 _p2.._p32、_p36.._p46（python patches/_pNN.py，从工程根运行；_p31 刷盘、_p32/_p36 底部栏与线性提示、_p37 菜单主题化、_p38 图形视口避让底栏、_p39 高精度/四元数/igamma/svl、_p40 上游特殊函数/调和数/LambertW/is_matrix、_p41 裁剪 Cephes Airy/Bessel、_p42 历史过渡（双 6 MiB OTA）及 Cephes misc/ellf、_p43 OTA 调为双 5 MiB/storage 5.875 MiB 与 Netlib/CAS 调研报告、_p44 Li/spline/lsq 非线性最小二乘与复数 polylog、_p45 TinyMT 随机源/复数高精度/lsq 与 spline 选项/3D 曲面与主题底栏、_p46 参数/隐式/等高线 3D 与 PNG 导出；_p33.._p35 已撤回）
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
8. **词法表已恢复完整**：`_p25.py` 从 `giac-ref` 基础表 + `static_lexer_full.h/_ .h` 生成过滤后的 `static_lexer.h/-_.h`（按当前编译宏求值 `#if`、只保留 `at_*` 有**活动定义**的条目，排除绘图/IO/UI），当前 **760 命令**（含 `expand`、统计、`erf/Psi/Zeta`、`laplace/ztrans`、`svd`、`fft`、`harmonic`、`LambertW`、`lgamma`、`ugamma`、`is_matrix`、`Airy_Ai/Bi`、`BesselJ/Y/I/K`、`Si/Ci/Ei/Shi/Chi/Dawson/FresnelS/C/expn/polylog/Li/spline/lsq/LSQ`、`EllipticK/E/F`、`JacobiSN/CN/DN/AM`、`randseed/randstate/randperm/plot3d/plotparam3d/plotcontour3d/implicitplot3d` 等；`sample` 词法项已纠正）；改编译宏后需重跑 `patches/_p25.py`。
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
30. **WiFi/Web 归档与分区调整**：`ce_web`、Web 键盘/OTA、`test_web_calc.py`、`build_web_assets.py`、`docs/web-calculator.md` 全部移至 `archive/wifi-web/`（README 含恢复步骤）；`firmware/main/CMakeLists.txt` 不再 REQUIRES `ce_web`，启动日志无 WiFi/httpd。`_p42.py` 将 `firmware/partitions.csv` 调整为 `ota_0` 0x20000（6 MB）、`ota_1` 0x620000（6 MB）、`storage` 0xC20000（3.875 MB，FAT），16 MB Flash 全部分配；OTA 余量由 19% 升到 39%。storage 位置/容量改变，旧固件的数据不保留，首次启动自动格式化并挂载（启动日志 `AppVar store at /storage, 3900 KB total`）。`_p43.py` 按用户要求把两个 OTA 槽回收到 **5 MiB**（`ota_0` 0x20000、`ota_1` 0x520000），把 `storage` 改为 **0xA20000 / 0x5E0000（5.875 MiB，FAT，约 6.16 MB）**，把腾出的空间全部给用户存储；当前镜像 `0x3c86f0` 在 5 MiB 槽内余量 `0x137910`（1,277,200 B，24%）。storage 偏移再次改变，旧数据仍不保留，首次启动自动格式化挂载。
31. **会话持久化与缓存（2026-12-19 修复）**：`ce_fs.c` 的 AppVar 缓存改为 LRU（`stamp`/`s_use_seq`）；KhiCAS 正常退出（QUIT）后 `app_main` 先 `ce_fs_flush_all()` 再回启动器；KhiCAS 每条命令前的 `session.xw` 自动快照只进缓存（避免每算一次写 Flash ~500 ms），而显式保存（`=>`、File 菜单保存、退出）与脚本保存经 `_p31.py` 在 `save()`/`save_script()` 末尾刷盘，因此 `=>` 后立即复位也不会丢会话。`ce_fs_forget()` 在恢复示例、Files 删除、写入 `refdemo` 前使缓存失效；`ce_examples_install()` 写文件前也调用它。`tools/khicas_link.py::reset()` 改用 esptool 的 USB-Serial-JTAG 硬复位序列（Windows `usbser.sys` 只在 RTS 变化时下发控制线，且需补写 DTR；旧裸 RTS 脉冲实测仅 1/4 成功）。
32. **底部软键栏、菜单主题化、图形视口与 2D 数学输入（2026-12-19）**：`_p32.py` 把 `LINE_DISP_MAX` 从 14 降到 13，`os_draw_string_small()` 在 `y==C58 && bg==COLOR_SELECTED` 时改由 `ce_port_khicas_menubar()` 转发（`ce_port` 只保存钩子，`ce_ui` 注册）；`ce_ui.c` 在 y=220..239 画 20 px 主题化底部栏（`C_FG` 底、纯蓝 CE 索引 3 顶线与 `1..5` 键号、`C_BG` 标签、3 px 分隔线；2D 编辑器第五键为 `Eval`），并把标签缓存进 `overlay_hook` 以便清屏/截屏后自动重绘；`_p36.py` 把标签改为 `Algebra/Calculus/Plot/Chars/File/Eval`。2D 编辑器线性提示上移到 `MIE_Y1=C58-10`、`MIE_TXT=C58-7`、`MIE_BOT=C58+6`。**2D 数学输入保持上游所见即所得语义**（`_p33.._p35` 已撤回）：直接键入 `1/2+1/3` 时 `+1/3` 进入分母得到 `3/7`；按右方向键离开分母后 `1/2→right +1/3`=5/6、`1/2→right *3`=3/2、`1/2→right /3`=1/6。KhiCAS 菜单也走主题钩子：`_p37.py` 给 `menufr.cc` 增加 `KHICAS_MENU_BOTTOM=220`、`KHICAS_MENU_ROW_H=17`，File 菜单可见 11 行并可滚动，面板/行/滚动条由 `ce_ui.c` 的 `khicas_menu_panel/row/scrollbar` 绘制（圆角边框、蓝色标题线与键号、选中行反色、复选框/分隔线）；`ce_port` 转发对应钩子。`_p38.py` 在 `giac-port/kdisplay.cc` 定义 `KHICAS_PLOT_HEIGHT (LCD_HEIGHT_PX - STATUS_AREA_PX - 20)` = 202，`Graph2d::draw/autoscale/orthonormalize/update/tracemode_set/init_tracemode` 与 `fltk_draw` 的 `myw` 全部改用该高度，曲线、x 轴刻度/标签与 y 轴标签完整落在 y=18..219（20 px 底栏不再遮挡 plot 内容）。`verify_khicas.py` 的 **M 组 5 项**改为模拟真实按键（直接嵌套 3/7、right 后 5/6、right 乘除、`2^10`、矩阵多行历史），B 组增加 **F5 菜单主题化与滚动(不遮底栏)** 1 项（检查选中行完整位于 y<=209、底栏 y=220..239 不变），plot 项增加底部标签绿像素>50、底栏区域无纯绿、底栏像素不变检查；A 组结果比较增加顶层和/积交换等价归一化（giac 返回顺序偶有变化）。
33. **p45：随机源、复数高精度、lsq/spline 选项与 3D 曲面（2026-12-19）**：随机数统一为每 context 的 TinyMT32（`tinymt32.cc`；`global.h` 区分 ESP32_PORT 与旧 TICE/FXCG 分支）；ESP32 首次取随机数时用 `esp_fill_random` 自动熵播种（主机用时间/时钟混合）；新增 `srand(seed)`/`srand(8-int state)`/无参 `srand()`（返回种子）、`randseed()`、`randstate()` 及 `randperm`。`rand(n)`、`shuffle`、`rand_k_n` 用拒绝采样消除 `r==rand_max2` 越界与偏差；`sample(v,n)` 改为无放回，第三参数 bool 控制有放回、权重向量可选第四 bool；`kmoyal/kmisc` 等处所有 `std::rand` 统一到 `giac_rand`。`khighprec.cc` 增加复数 HP（复数算术、`exp/ln/sqrt`、三角/双曲/反函数、整数/有理幂、`LambertW` 主支 Halley，15–120 位）；`kgen.cc` 用 `make_complex_gen` 直接打印两块 `_FRAC`。`lsq` 支持 weights/fixed/tol/maxfev/info=1（诊断 `[solution,[info,nfev,rms,maxres]]`）；`spline` 含端点并支持末参数 1 / `extrapolate=1` 外推。3D：`plot3d(f,x=a..b,y=c..d[,z=..,grid=N])` 生成 `__plot3d__` marker 与高度场网格（默认 21×21；上限 `nx<=121,ny<=81`），`kdisplay.cc` 的 `displaygraph3d` 用自定义画家算法渲染（蓝→青→橙渐变、三角面片+边缘、包围盒和 X/Y/Z 轴、HUD `3D yaw/pitch/zoom`）；方向键旋转，F1 线框，F2/F3 缩放，F4 坐标轴，F5 重置，QUIT/EXIT/AC/MENU 退出；主题底栏必须调用 `os_draw_string_small(0,C58,COLOR_BLACK,COLOR_SELECTED,"Wire|Zoom +|Zoom -|Axes|Reset",false)`（C58=214，hook 仅在此坐标/颜色触发；不要用 58）。`verify_khicas.py` 新增 32 个 CAS 用例与 2 个 B 组 3D 用例（渲染/底栏、旋转/线框/缩放/重置/退出，保存 `ui_plot3d_*.png`）。
34. **p46：参数曲面、隐式等值面、等高线与 PNG 导出（2026-12-20）**：`giac-port/kplot3d.h/.cc` 统一 `Plot3DScene {kind,nv,levels,xmin..zmax,vx/vy/vz,faces,segments}`（顶点归一化到 [-1,1]），marker 标签 `__plot3d__`/`__plot3d__param`/`__plot3d__implicit`/`__plot3d__contour`；`print(0)` 会给标签加引号，`plot3d_tag_of` 必须剥引号。`plot3d(f,...)` 保留高度场，首参为向量时转 `plotparam3d([fx,fy,fz],u=a..b,v=c..d[,grid|nu|nv])`，首参为方程时转 `implicitplot3d(F,...[,grid|nx|ny|nz])`；`plotcontour3d(f,x=a..b,y=c..d[,z=..,levels|contours,grid|nx|ny])`。参数默认 17×17（3..41），隐式默认 11³（5..19），等高线默认 31×31（5..61）、levels 默认 10（2..32）。隐式用 6-tet marching tetrahedra，共享边缓存必须用全局网格角点排序对作 key（只用轴向边会与面/体对角线碰撞，产生破洞）；等高线用 marching squares（nb=1/3 与 nb=2 非鞍点/cell 直接连两交点、nb=2 对角做鞍点配对），交点插值必须 `t=(L-vv[a])/(vv[b]-vv[a])`，不要写反分母（写反会把所有点钳到格点，呈虚线）。`kdisplay.cc` 的 `displaygraph3d` 改为通用画家渲染：Z 轴向上，旋转后 `y2=cp*y1+sp*Z`、`z2=-sp*y1+cp*Z`，面/线段按深度排序，隐式光照对比度调低；等高线默认粗线，F1 在 `Wire`/`Thick` 切换，F2/F3 缩放，F4 轴，F5 重置，方向键旋转，Exit/Quit 退出。`STO>` 调 `ce_screen_export_png("/storage/plot3d.png",&bytes)`（`ce_port.h`/`ce_screen.c`：快照→调色板→`kpng_encode_palette8`→`fopen/fwrite`，返回 PNG 字节数或负错误码），HUD 临时显示 `Saved plot3d.png (N B)`；Studio `ce_apps.c` 将 `.png` 以蓝色徽标列出，并显示 PNG 尺寸/字节元数据而不按文本打开。验证：主机 `tools/test_giac_host.py` **218/218**；真机 B 组 **22/22，157.6 s**，完整默认回归 **251/251，430.4 s**（新增 `ui_plotparam3d_*`、`ui_plotimplicit3d_*`、`ui_plotcontour3d_*`、`ui_plot3d_export*.png`、`ui_plot3d_studio_files.png`）；固件 **0x3c86f0（3,966,704 B，5 MiB OTA 余量 0x137910 = 1,277,200 B，24%）**，COM3 烧写校验通过；活动词法表 **760 命令**（502 kept + 258 added）。限制：高度场/参数网格/显式等值面/高度场等高线；无填充等高线、色标/刻度、透明度、裁剪、动画、CSV/OBJ/SVG 导出；详见 §9.20 与 `docs/research/cas-comparison-2026-12-20.md`。

## 4. 已知限制

- 高精度：`evalf(expr,ndigits)` 支持 15–120 位软件定点实现（`khighprec.cc`，tommath，无 MPFR）：覆盖 `pi/euler_gamma/e`、有理数/小数、四则运算、整数幂及 `sqrt/exp/ln/sin/cos/tan/asin/acos/atan/sinh/cosh/tanh/abs`，以及 `LambertW` 的实数主支/下支；_p45 起也支持 15–120 位复数高精度（复数四则、`exp/ln/sqrt`、三角/双曲/反函数、整数/有理幂及 `LambertW` 主支任意复数；下支仅实数）。仅精确整数/有理/`i` 输入保证满精度，`_DOUBLE_` 字面量保持 double；其他函数/分支或超范围仍提示 `Longfloat library not available`。`quaternion(...)` 已移植四元数构造、加减乘除、共轭、实部、模与整数幂；`igamma(a,x)`、`svl(M)` 已注册；另新启用 `lgamma(x)`、`ugamma(a,x)`（上不完全伽马，数值用 `evalf`）、`harmonic(n)` / `harmonic(e,n)`（`harmonic(e,inf)`→`Zeta(e)`）、`is_matrix(M)` 及 `LambertW(x[,n])`（n=0/-1，含符号求导与 0 点 Taylor 展开）。Airy/Bessel 已通过裁剪 Netlib Cephes（`giac-port/cephes/`，无第三方库）实现实数双精度 `Airy_Ai/Bi` 和整数阶 `BesselJ/Y/I/K`（大小写命令，数值及符号回退；支持负阶/负自变量奇偶关系，K 阶数 >31 用稳定递推）；复数/非整数阶 Bessel 与 Airy/Bessel 高精度仍未支持。Cephes misc/ellf 已移植（`kcephes_more.cc`）：`Si/Ci/Ei/Shi/Chi/Dawson/FresnelS/FresnelC/expn(n,x)/polylog(n,x)` 及 `EllipticK(m)/EllipticE(m)`、`EllipticE(phi,m)/EllipticF(phi,m)`、`JacobiSN/CN/DN/AM(u,m)`，实数双精度；椭圆积分参数为 m=k²，`m=1` 的 F 仅 |phi|<π/2，非实数/越界/不支持分支逐项符号回退（如 `Si(x)`）。_p44 新增：`Li(x)=Ei(ln(x))`（`Li(2)`→1.04516、`Li(0.5)`→-0.378671，实数正域；负/复域经 Ei 可能保持符号）、`spline(xs,ys,x[,degree])`（上游符号三次/指定次数样条；符号 x 返回分段多项式；_p45 起端点可达，默认仅插值区间内，附加末参数 1 或 `extrapolate=1` 开启外推）、`lsq`/`LSQ`（保留上游线性/约束最小二乘，另支持 `lsq([residuals...],[vars...],[initial...])` 的实数双精度 Levenberg–Marquardt 非线性最小二乘，残差=0 形式；默认返回解向量，_p45 起支持 `weights=[...]`/`fixed=[...]`/`tol`/`maxfev`/`info=1`（诊断返回 `[solution,[info,nfev,rms,maxres]]`），残差/维度不合法报错）、`polylog(n,z)`（Cephes 复数核，整阶 n∈[-1,170]，复数 z 或实轴 x>1 走复主值/下割线分支，如 `evalf(polylog(2,2))`→`2.4674-2.17759*i`、`evalf(polylog(1,2))`→`-3.14159*i`；实轴 x≤1 仍用原实核）。复数/非整数阶 Bessel 与复数 Airy 仍不支持（实数高精度保留）；_p45 起 `evalf` 支持复数高精度（见上），随机数统一为 per-context TinyMT32（默认固定 1234567，首次随机/无参 `srand()` 可硬件熵初始化，`srand(seed/state)`、`randseed()`、`randstate()` 可复现）；`sample` 无放回/加权、`randperm` 已加；3D `plot3d` 为高度场自定义渲染，详见 §3.4 第 33 条与 §9.19；_p46 起增加参数/隐式/等高线与 PNG 导出，详见 §3.4 第 34 条与 §9.20。
- 随机数：_p45 起统一 TinyMT32（每 context），默认固定种子 1234567，ESP32 首次随机或 `srand()` 用硬件熵初始化；`srand(12345)`、`srand(randstate())` 可复现，`randseed()` 查询最后一次种子；`sample(v,n)` 无放回，`sample(v,n,true)` 有放回，`sample(v,n,weights[,true])` 加权；新增 `randperm`。现有 Poisson/几何/卡方/t/F 等分布此前已在 kmoyal；TinyMT32 不是密码学安全。
- 3D 绘图：`plot3d(f,x=a..b,y=c..d[,z=..,grid=N])` 高度场（默认 21×21，上限 121×81，自动 z 留白 6%）；`plotparam3d([fx,fy,fz],u=a..b,v=c..d[,grid=N|nu=|nv=])` 参数曲面（默认 17×17，3..41）；`implicitplot3d(F,x=a..b,y=c..d,z=e..f[,grid=N|nx=|ny=|nz=])` 与 `plot3d(方程,...)` 隐式等值面（默认 11³，5..19，marching tetra，网格封闭）；`plotcontour3d(f,x=a..b,y=c..d[,z=..,levels=N|contours=N,grid=N])` 高度场等高线（默认 31×31、levels=10，范围 grid 5..61、levels 2..32）。所有图共用自定义画家渲染（蓝→青→橙渐变、包围盒/坐标轴、HUD），方向键旋转、F1（高度/参数 `Wire`，等高线 `Thick`）、F2/F3 缩放、F4 坐标轴、F5 重置、Exit/Quit 退出；`STO>` 导出 320×240 8-bit 调色板 PNG 到 `/storage/plot3d.png`，HUD 提示 `Saved plot3d.png (N B)`，Studio Files 可看 `plot3d.png` 大小/元数据。限制：仅这些高度场/参数网格/显式等值面/等高线图型，不支持填充等高线、色标/刻度数值、透明度、裁剪、动画、OBJ/CSV/SVG 导出；隐式 11³ 为低面数近似，可用 `grid=15` 提高精度但更慢；每次导出覆盖同一文件。详见 §9.20。
- `log()` 是自然对数（`log10` 为常用对数）；`mod/rem` 不可靠，用 `irem()`；OPTN/MENU 键无响应。
- 已恢复：`integrate(exp(-x^2),x)`=`1/2*sqrt(pi)*erf(x)`、`integrate(exp(-x^2),x,-inf,inf)`=`sqrt(pi)`；统计命令（`mean/median/stddev/stdDev/variance/covariance/correlation/quartile1/3/quartiles`）；`sum(k,k,1,1000)`=`500500`（列表/求和在区间差 <10000 可用）；`erf/evalf(erf(1))`、`Psi/Zeta/polygamma`、`normal_cdf/normal_icdf`、`laplace/ztrans/residue/singular`、`gramschmidt/linspace/fft/qr/cholesky/hessenberg/svd(M,-2)/arclen` 等。
- 配置里 "2D history" 出厂默认开；2D 分式模板为所见即所得（分式后直接输入 `+ - * /` 仍留在分母内，按右方向键离开分母；见 §3.4 第 32 条）；串口线性输入仍可先发 `0x1c`。
- WiFi/Web 计算器已在 v0.3 归档（`archive/wifi-web/`）：WiFi 发包瞬间电流脉冲让背光整体闪烁，移除 WiFi 后 80 MHz 屏稳定；需要网络功能可按归档 README 恢复（需解决供电/背光滤波）。
- MicroPython 未集成：`/storage/*.py` 示例通过 giac 的逐行 `@@` Python-compat 语法执行（列表推导、`**` 等可用），不支持 `import`/模块/MicroPython 标准库。

## 5. 验收基线

- 改动后必跑：`python tools/verify_khicas.py --port COM3` 本地 A,B,M,S,C 组必须 **251/251**（D 组 AnySearch 联网 1 项另用 `--all` 验证，合计 252 项）；性能改动加跑 `bench_khicas.py` 并记录 `logs/bench_khicas.json`；UI/固件改动另做 Studio 截图（`logs/verify/ui_studio_*.png`）与 11 个示例冒烟。
- 当前实测（2026-12-20，最终固件 0x3c86f0，双 5 MiB OTA；`logs/verify_report.json`、`logs/bench_khicas.json`）：本地 verify **251/251，430.4 s**（A CAS 210 + B UI 22 + M 数学输入 5 + S Studio 8 + C 上位机 6；B 组新增 3D 参数/隐式/等高线与 STO> 导出 PNG 4 项，3D 截图 `ui_plot3d_*`、`ui_plotparam3d_*`、`ui_plotimplicit3d_*`、`ui_plotcontour3d_*`、`ui_plot3d_export*.png`、`ui_plot3d_studio_files.png`）；主机 `tools/test_giac_host.py` **218/218**；bench **30/30**：`2+2` 15.7 ms、`evalf(pi)` 16.3 ms、`evalf(sin(1))` 31.3 ms、`gcd` 28.1 ms、`isprime` 52.7 ms、`expand^30` 72.0 ms、`expand^50` 118.0 ms、`integrate sqrt` 定积分 212.9 ms、截屏 0.196–0.203 s。当前镜像 `0x3c86f0`（3,966,704 B，5 MiB OTA 槽余量 0x137910 = 1,277,200 B ≈24%；storage 5.875 MiB = 0x5E0000 ≈6.16 MB）。
- 历史基线（2026-12-19 _p45，固件 0x3bee50，双 5 MiB OTA）：本地 verify 247/247，359.8 s；bench `2+2` 18.0 ms、`evalf(pi)` 21.2 ms、`evalf(sin(1))` 24.0 ms、`gcd` 14.2 ms、`isprime` 60.2 ms、`expand^30` 79.9 ms、`expand^50` 105.2 ms、`integrate sqrt` 215.1 ms、截屏 0.198–0.215 s。
- 历史基线（2026-12-19 _p44，固件 0x3b3a70，双 5 MiB OTA）：本地 verify 213/213，298.7 s；bench `2+2` 17.8 ms、`evalf(pi)` 27.1 ms、`evalf(sin(1))` 12.8 ms、`gcd` 15.1 ms、`isprime` 50.3 ms、`expand^30` 69.7 ms、`expand^50` 100.1 ms、`integrate sqrt` 216.6 ms、截屏 0.205–0.220 s。
- 历史基线（2026-12-19 _p43，固件 0x3ab870，双 5 MiB OTA）：本地 verify 195/195，270.5 s；bench `2+2` 20.9 ms、`evalf(pi)` 23.0 ms、`evalf(sin(1))` 13.8 ms、`gcd` 22.0 ms、`isprime` 57.6 ms、`expand^30` 78.8 ms、`expand^50` 106.0 ms、`integrate sqrt` 220.5 ms、截屏 0.201–0.217 s。
- 历史基线（2026-12-19 双 6 MiB OTA 版，固件 0x3ab870）：本地 verify 195/195，282.8 s；bench `2+2` 20.8 ms、`evalf(pi)` 21.6 ms、`evalf(sin(1))` 17.5 ms、`gcd` 10.3 ms、`isprime` 57.8 ms、`expand^30` 77.7 ms、`expand^50` 106.1 ms、`integrate sqrt` 216.4 ms、截屏 0.208–0.215 s。
- 历史基线（2026-12-19 上一版，固件 0x3a12a0）：本地 verify 158/158，248.8 s；bench `2+2` 10.4 ms、`evalf(pi)` 19.7 ms、`evalf(sin(1))` 18.1 ms、`gcd` 20.0 ms、`isprime` 56.1 ms、`expand^30` 74.0 ms、`expand^50` 111.5 ms、`integrate sqrt` 213.9 ms、截屏 0.200–0.203 s。
- 历史基线（2026-12-19 上一版，固件 0x396f80）：本地 verify 138/138，225.1 s；bench `2+2` 21.0 ms、`evalf(pi)` 15.4 ms、`evalf(sin(1))` 19.1 ms、`gcd` 16.3 ms、`isprime` 53.2 ms、`expand^30` 87.3 ms、`expand^50` 94.4 ms、`integrate sqrt` 221.0 ms、截屏 0.199–0.217 s。
- 历史基线（2026-12-19 上一版，固件 0x3948d0）：本地 verify 122/122，206.2 s；bench `2+2` 17.3 ms、`evalf(pi)` 20.4 ms、`evalf(sin(1))` 19.2 ms、`gcd` 20.7 ms、`isprime` 49.6 ms、`expand^30` 92.8 ms、`expand^50` 111.9 ms、`integrate sqrt` 209.8 ms、截屏 0.207–0.218 s。
- 历史基线（2026-12-19 上一版，固件 0x38c470）：本地 verify 105/105，184.2 s；bench `2+2` 10.4 ms、`evalf(pi)` 22.1 ms、`evalf(sin(1))` 20.5 ms、`gcd` 21.0 ms、`isprime` 55.9 ms、`expand^30` 72.7 ms、`expand^50` 127.8 ms、`integrate sqrt` 216.3 ms、截屏 0.198–0.201 s。
- 历史基线（2026-12-19 上一版，固件 0x38c1b0）：本地 verify 100/100，162.4 s；bench `2+2` 18.3 ms、`evalf(pi)` 10.0 ms、`evalf(sin(1))` 15.3 ms、`gcd` 16.4 ms、`isprime` 52.1 ms、`expand^30` 77.4 ms、`expand^50` 103.6 ms、`integrate sqrt` 209.3 ms、截屏 0.200–0.215 s。
- 历史基线（2026-12-18，v0.3 初版，固件 0x38bbd0）：本地 verify 92/92，143.1 s；bench `2+2` 11.1 ms、`evalf(pi)` 20.0 ms、`evalf(sin(1))` 10.3 ms、`gcd` 17.3 ms、`isprime` 40.0 ms、`expand^30` 79.9 ms、`expand^50` 119.9 ms、`integrate sqrt` 216.7 ms、截屏 0.200–0.207 s。
- 历史基线（2026-12-17，无 Web/启动器，优化后）：`2+2` 111→11.9 ms、`evalf(sin(1))` 311→21 ms、`gcd` 523→11.8 ms、`isprime` 587→42.8 ms、`expand^30` 608→76 ms、`expand^50` 694→~110 ms、`integrate sqrt` 定积分 1250→354.8→210 ms（放宽后走 `intgab` 引擎）、截屏 804→205 ms、verify 180→138.4 s（当时含 AnySearch 共 93/93）。
- 历史综合记录：`docs/research/giac-port-audit.md`（§9 上板实录）；Eigenmath 归档说明：`archive/eigenmath/README.md`。
