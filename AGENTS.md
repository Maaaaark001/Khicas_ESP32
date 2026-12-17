# AGENTS.md — KhiCAS@ESP32-S3 工程手册

> **唯一引擎方案：KhiCAS / giac**（KhiCAS 外壳 `ti-ce-main` + giac 内核 `giac-port` + `ce_port` + `lodepng`）。
> Eigenmath 方案已归档到 `archive/eigenmath/`，不再参与构建与维护。
> 使用教程见 `教程.md`；移植排错见 `docs/research/giac-port-audit.md`；加速见 `docs/research/esp32-speed-optimization.md`；文档索引 `docs/README.md`。

## 0. 现状速览

| 项 | 状态 |
|---|---|
| 固件 | `firmware/`（ESP-IDF v6.1.1，`calc.bin` ≈3.52 MB / 0x382cd0，factory 4 MB 余量 12%；已放宽 XLIGHT 并恢复完整词法表） |
| 目标板 | ESP32-S3 N16R8（16 MB QIO Flash@80M + 8 MB Octal PSRAM@80M，240 MHz）；原生 USB = COM3（303A:1001） |
| 屏幕 | 2.8 寸 320×240 横屏 ST7789，SPI2 40 MHz；SCL12 / SDA11 / CS10 / DC9 / RES14 / BLK13 |
| 输入 | 串口键盘（实体键矩阵未做）；UART0 2 Mbps；`Ctrl-]`(0x1d) 截屏 |
| 串口协议 | `#KPNG 320 240 <bytes>`+base64+`#KPNGEND` 截屏；`#KRES\t<expr>\t<result>\n`；`0x1c` 线性 / `0x1e` 2D |
| 验证 | `tools/verify_khicas.py` **93/93**（138.4 s，2026-12-17 放宽 XLIGHT/恢复完整词法表后复测）；`tools/bench_khicas.py` 30/30 |
| 性能（实测） | `2+2` 11.9–22 ms（测量下限）· `evalf(sin(1))` 21 ms · `gcd` 11.8 ms · `isprime` 42.8 ms · `expand^30` 76 ms · `integrate(sqrt(1-x^2),x,-1,1)` 210 ms · 截屏 0.205 s |
| 待办 | 实体键盘矩阵接线；`khicas_helper.py` 真实窗口交互实测；脚本编辑器执行验证；上游 `quater.cc`（四元数）等可选模块移植评估 |

## 1. 目录结构

```
firmware/
├─ main/app_main.c            # NVS → ce_screen_init → ce_fs_init → ce_input_init/start → khicas_start
├─ components/
│  ├─ khicas/                 # khicas_glue.cc / khicas_stubs.cc / shim/（giac 桥接头 + prelude）/ CMakeLists
│  ├─ ce_port/                # CE OS 层：ce_screen.c(ST7789+DMA+PNG)、ce_input.c、ce_fs.c、ce_misc.c
│  └─ lodepng/                # kpng_wrap.cc：8-bit 调色板 PNG 编码（源在 lodepng-master/）
├─ sdkconfig / sdkconfig.defaults   # 80M Flash/PSRAM、240 MHz、堆投毒关闭、ICache 32K/DCache 64K
└─ partitions.csv             # nvs 24K + phy 4K + factory 4MB + storage 12MB
ti-ce-main/                   # KhiCAS 外壳（已打补丁）＋ src/tommath
giac-port/                    # giac 内核工作副本（已打补丁）；giac-ref/ 为未改动的上游参考
lodepng-master/               # lodepng 上游源码
patches/                      # 上游改动的幂等补丁 _p2.._p25（python patches/_pNN.py，从工程根运行）
run_helper.bat                # 一键启动 tools/khicas_helper.py（TI-84 Plus CE 键盘 + 串口 + 截屏 + AnySearch）
tools/                        # khicas_link.py / khicas_helper.py / verify_khicas.py / bench_khicas.py
                              # build_khicas_esp32.sh（单文件体积探测）；build_giac_{host,esp32}.sh + giac-host/
logs/                         # 只保留交付物：verify_report.json、verify/*.png、bench_*.json、probe_extra.json
docs/                         # README.md、research/giac-port-audit.md、research/esp32-speed-optimization.md
archive/eigenmath/            # 已弃用的 Eigenmath 方案（源码/host/sim/旧文档，见其 README.md）
```

## 2. 环境与命令

```bash
source /c/Espressif/tools/esp-idf-env.sh   # 必须先 source；用 idf，不要用 idf.py
cd firmware && idf build && idf -p COM3 flash
python tools/verify_khicas.py --port COM3
python tools/bench_khicas.py --port COM3 --out logs/bench_khicas.json
```

- 全量构建约 90 s，增量 10–20 s；修改源码/CMake 后必要时 `touch`（ninja 按时间戳判断）。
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
14. **串口注意**：按键/字符逐字节间隔 0.05 s；打开串口前把 DTR/RTS 拉低否则复位；`eval()` 结果后补一次"收尾回车"；`0x1c` 切线性模式（否则默认 2D 模板把 `1/3+1/6` 重排成 `1/(3+1/6)`）。
15. **闲置熄屏/唤醒**：`getkey()` 在 `j==joff`（约 100 s 无键）时 `boot_TurnOff()` 只关背光；ESP32 无 ON 键（`kb_On=0`），`boot_TurnOn()` 永不执行 → 看起来"息屏后打字也不亮"。`ce_input.c` 在任意串口字节/矩阵键到达时调 `ce_screen_wake()`（`ce_screen.c` 维护 `s_backlight_on`）重新点亮背光，按键本身照常生效。

### 3.3 显示与性能

16. **`esp_lcd_panel_draw_bitmap()` 颜色 DMA 异步**：`blit_rows()` 的 `s_band` 必须双缓冲交替（`s_band_sel ^= 1`），否则下一带展开覆盖 DMA 仍在读的缓冲 → 物理屏整带重影/跳行。
17. **内存布局**：`s_vram`（含字形池尾）/`s_band`/`s_pal` 优先内部 SRAM（失败回退 PSRAM）；PSRAM 影子帧 `s_shadow` + 16 行带 `memcmp` 脏带刷新；`alloc_hot()` 让 ≤4 KB 对象优先内部 SRAM（保留 64 KB 内部堆余量）。
18. **发布配置**：`HEAP_POISONING_DISABLED`；`khicas` 组件 `-O3 -fomit-frame-pointer -fno-strict-aliasing -flto`；ICache 32 KB / DCache 64 KB；`MP_31BIT`。
19. **回退项**：Flash 120 MHz（Octal PSRAM 80M 与 Flash 120M 不兼容，IDF 断言失败）；`MP_16BIT`（无收益）；float32 快路径（无收益）。
20. **截屏提速**：lodepng `windowsize=256 / nicematch=32 / lazymatching=0`；UART0 波特率 2 Mbps（原 115200 拖慢每帧 ~0.45 s）。
21. **构建**：`idf` 是 shell 函数（`idf.py` 会被 bash 当脚本执行）；`-Werror` 比主机严（如 `-Wstringop-truncation` 用 `snprintf`）。
22. **GCC 15.2 LTO ICE**：`-flto` 下曾复现 `kseries.cc` 的 `stable_sort` 模板在 IRA pass 段错误（`__merge_sort_with_buffer.isra`），CMake 里只给该文件加 `-fno-ipa-sra` 规避（保留其余 LTO）；偶发其它函数（如 `klin.cc:contains`）ICE 重跑 `idf build` 即可通过。

## 4. 已知限制

- `evalf(pi,20)` 不支持高精度；`quaternion(...)` 仍未求值（上游 `quater.cc` 依赖新版 `gen_user`/char2 API，未移植）；`igamma(1,2)` 仍原样返回；`svl` 未启用（SVD 用 `svd(M)` 或 `svd(M,-2)` 取奇异值）。
- `log()` 是自然对数（`log10` 为常用对数）；`mod/rem` 不可靠，用 `irem()`；OPTN/MENU 键无响应。
- 已恢复：`integrate(exp(-x^2),x)`=`1/2*sqrt(pi)*erf(x)`、`integrate(exp(-x^2),x,-inf,inf)`=`sqrt(pi)`；统计命令（`mean/median/stddev/stdDev/variance/covariance/correlation/quartile1/3/quartiles`）；`sum(k,k,1,1000)`=`500500`（列表/求和在区间差 <10000 可用）；`erf/evalf(erf(1))`、`Psi/Zeta/polygamma`、`normal_cdf/normal_icdf`、`laplace/ztrans/residue/singular`、`gramschmidt/linspace/fft/qr/cholesky/hessenberg/svd(M,-2)/arclen` 等。
- 配置里 "2D history" 出厂默认开；串口线性输入先发 `0x1c`。

## 5. 验收基线

- 改动后必跑：`python tools/verify_khicas.py --port COM3` 必须 93/93；性能改动加跑 `bench_khicas.py` 并记录 `logs/bench_khicas.json`。
- 当前实测（2026-12-17，详见 `docs/research/esp32-speed-optimization.md` §0）：`2+2` 111→11.9 ms、`evalf(sin(1))` 311→21 ms、`gcd` 523→11.8 ms、`isprime` 587→42.8 ms、`expand^30` 608→76 ms、`expand^50` 694→~110 ms、`integrate sqrt` 定积分 1250→354.8→210 ms（放宽后走 `intgab` 引擎）、截屏 804→205 ms、verify 180→138.4 s（93/93）。放宽后镜像 0x382cd0（3.52 MB，4 MB factory 余量 12%）。
- 历史综合记录：`docs/research/giac-port-audit.md`（§9 上板实录）；Eigenmath 归档说明：`archive/eigenmath/README.md`。
