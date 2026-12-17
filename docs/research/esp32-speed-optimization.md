# KhiCAS on ESP32-S3 运算加速专项分析与落地方案

> 日期：2026-12-16（2026-12-17 补 §0 实施结果）。目标板 ESP32-S3 N16R8（双核 Xtensa LX7 @240 MHz、512 KB SRAM、
> 8 MB Octal PSRAM@80 MHz、16 MB QIO Flash@80 MHz）。固件 = ESP-IDF v6.1.1 +
> KhiCAS（giac-port / ti-ce-main）+ ce_port + lodepng。KhiCAS 是唯一引擎，Eigenmath 已归档到 `archive/eigenmath/`。
>
> 本文分三部分：实测基线（可直接复测）、平台硬件能力盘点、按收益/风险排序的
> 可落地优化项。所有"预期收益"都是基于硬件特性的估算，**每一项落地后都必须用
> `tools/bench_khicas.py` 复测**（脚本见 §1.3）。

---

## 0. 实施结果（2026-12-17）

下面 §1 的基线是优化前的平台画像；本节记录已经落地的优化、实测收益与回退项。
复测数据在 `logs/bench_baseline.json`、`logs/bench_p0.json`、`logs/bench_p1.json`、
`logs/bench_p1c.json`、`logs/bench_final.json`（默认输出 `logs/bench_khicas.json`）。

### 0.1 已落地项

| 项 | 改动 | 位置 |
|---|---|---|
| A1 | `CONFIG_HEAP_POISONING_DISABLED=y`（发布构建关闭全面堆投毒） | `firmware/sdkconfig`、`sdkconfig.defaults` |
| A2 | `khicas` 组件 `-O3 -fomit-frame-pointer -fno-strict-aliasing` | `firmware/components/khicas/CMakeLists.txt` |
| A3 | 缓存扩容：ICache 16→32 KB、DCache 32→64 KB | `sdkconfig`、`sdkconfig.defaults` |
| B1 | 新增 `alloc_hot()`：≤4 KB 的对象（gen/ref_*/小 vector）优先内部 SRAM，保留 64 KB 内部堆余量，满/大对象回退 PSRAM | `firmware/components/khicas/khicas_stubs.cc` |
| B2 | `s_vram`（帧缓存+字形池尾）、`s_band`、`s_pal` 优先分配内部 SRAM（不足回退 PSRAM）；启动日志打印 `vram 75 KB in internal SRAM, internal free ... KB` | `firmware/components/ce_port/ce_screen.c` |
| B3 | 脏带刷新：新增 PSRAM 影子帧 `s_shadow`，16 行一带 memcmp，仅发送变更带；整屏 42 ms 才变为只发改动的带 | `ce_screen.c` |
| B3' | 去掉 `getkey()` 键到达时的重复 `sync_screen()`（`getkey` 入口已同步；CE 上它是空操作，本移植却是一次全屏 SPI 刷新）→ 每次按键省一整帧 | `patches/_p22.py`（`k_csdk.c`） |
| P5 | lodepng 编码参数：`windowsize=256, nicematch=32, lazymatching=0`（主机实测 5× 快、体积 +19%） | `firmware/components/lodepng/kpng_wrap.cc` |
| P5' | UART0 控制台波特率 115200→2 000 000（USB 口忽略波特率；UART0 仍是 stdout 的伴路，115200 下限速拖慢每帧截屏 ~0.45 s） | `firmware/components/ce_port/ce_input.c` |
| E2 | `khicas` 组件 `-flto`（+ INTERFACE `-flto` 链接选项，镜像缩小 136 KB） | `components/khicas/CMakeLists.txt` |

同时修复了两个显示缺陷（见 `docs/research/giac-port-audit.md` §9.11）：
`ce_screen.c` 的单 band 缓冲区在异步 DMA 传输期间被下一带覆盖（改为双缓冲），
以及线性模式下 `mi_hist_shows()` 误触发 2D 结果编辑器导致结果重复打印（`patches/_p23.py`）。

### 0.2 实测对比（真机 COM3，ms；轮询 10 ms，故 11–22 ms 一档为测量下限）

| 表达式 | 基线 | P0 (A1–A3) | P1 (B1+B2) | P1c (+B3/B3′/P5) | 最终 (含 LTO) | 总提速 |
|---|---:|---:|---:|---:|---:|---:|
| `2+2` | 111.2 | — | 92.8 | 23.0 | **11.9** | ~9× |
| `evalf(sin(1))` | 310.7 | 256.4 | 238.2 | 11.0* | **21.0*** | ~15× |
| `gcd(123456789,987654321)` | 523.4 | 433.2 | 397.3 | 11.0 | **11.8** | ~44× |
| `isprime(2147483647)` | 587.4 | 484.3 | 358.6 | 55.6 | **42.8** | ~14× |
| `expand((x+1)^30)` | 607.5 | 485.2 | 365.6 | 73.7 | **74.6** | ~8× |
| `integrate(sqrt(1-x^2),x,-1,1)` | 1249.6 | 887.9 | 903.8 | 346.8 | **354.8** | ~3.5× |
| 截屏（Ctrl-]） | 804 | 804 | 804 | **201** | **201** | ~4× |
| `verify_khicas.py` 总用时 | ~180 s | — | — | — | **135.6 s** | — |

\* 11–22 ms 落在 10 ms 轮询量化档内，属同一下限，差异是测量噪声。

> 2026-12-17 后续（`giac-port-audit.md` §9.12）：放宽 XLIGHT + 恢复完整词法表（714 命令，`RELEASE`/`WITH_SHEET`），
> `calc.bin` 3.10→3.52 MB（4 MB factory 余量 12%）。复测：`integrate(sqrt(1-x^2),x,-1,1)` 354.8→**210.2 ms**，
> `expand^30` 76.1 ms、`isprime` 49.2 ms、截屏 0.205 s，verify 93/93（138.4 s），bench 30/30。

结论：最大收益来自"消除屏幕刷新开销"（脏带刷新 + 去掉重复全屏 sync + band 双缓冲 +
内部 SRAM 帧缓存）——典型表达式往返从 ~111 ms 降到 ~12 ms，且顺带把软 double 的
`evalf`、`gcd` 等全部拉低到测量下限；真正耗时的重符号计算只剩 `integrate(sqrt)`
（150–355 ms）与 `expand((x+1)^50)`（~106 ms）。P3（tommath/数论算法改造）因此
**不需要再做**：`gcd` 已到下限、`isprime` 42 ms 可接受。

### 0.3 试过但没有保留的项

| 项 | 结果 |
|---|---|
| A5 Flash 120 MHz | IDF 静态断言拒绝：Octal PSRAM 80 MHz 与 Flash 120 MHz 在 240 MHz CPU 下不兼容（`FLASH and PSRAM Mode configuration are not supported`），回退 80 MHz |
| D1 `MP_16BIT` 替代 `MP_31BIT` | 15-bit limb 数翻倍抵消了 32 位除法的收益：`2^100` 120→127 ms、`isprime` 359→371 ms、`det 2×2` 310→398 ms，已回退 |
| C1 float32 数值快路径 | 实测 `evalf(pi/sin/sqrt)` 已到 11–22 ms 测量下限，单精度快路径无可测收益，为规避精度/判定风险不做 |
| E1 热函数 IRAM | 内部 SRAM 留给 `s_vram`+热对象池更划算；剩余重计算（`integrate`）改动面大，未做 |

---

## 1. 实测基线（2026-12-16）

### 1.1 当前构建配置

| 项 | 当前值 | 来源 |
|---|---|---|
| CPU | 240 MHz，双核（`CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y`） | `firmware/sdkconfig` |
| 指令缓存 | **16 KB**，8 路，32 B 行（`CONFIG_ESP32S3_INSTRUCTION_CACHE_16KB=y`） | sdkconfig:1942 |
| 数据缓存 | **32 KB**，8 路，32 B 行（`CONFIG_ESP32S3_DATA_CACHE_32KB=y`） | sdkconfig:1962 |
| Flash | 16 MB，QIO，80 MHz（40 MB/s 理论上限） | sdkconfig.defaults |
| PSRAM | 8 MB，Octal，80 MHz（8 线 DDR，理论 160 MB/s） | sdkconfig.defaults |
| 编译优化 | `CONFIG_COMPILER_OPTIMIZATION_PERF=y`（IDF 即 `-O2`），无 LTO | sdkconfig:970 |
| 断言 | 开启（`CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_ENABLE=y`） | sdkconfig:972 |
| 堆投毒 | **开启** `CONFIG_HEAP_POISONING_COMPREHENSIVE=y`（每次 free/alloc 做填充与检查） | sdkconfig.defaults:31 |
| giac 编译宏 | `MP_31BIT`、`DOUBLEVAL`、`XLIGHT`、`WITH_*` 若干；`-fno-rtti -fno-exceptions -w` | `components/khicas/CMakeLists.txt` |
| 内存使用 | 内部 SRAM 启动后空闲约 335 KB；PSRAM 空闲约 8189 KB；应用 2.8 MB / 4 MB 分区 | 启动日志 / `idf.py size` |
| 任务划分 | 输入任务 core0；KhiCAS/giac 任务 core1（屏幕刷新也在 CAS 任务里同步做） | `ce_port` |

### 1.2 关键内存事实（直接决定优化方向）

1. **所有 C++ `new` 和 `giac_small_alloc` 都强制走 PSRAM**
   （`khicas_stubs.cc`：`heap_caps_malloc(n, MALLOC_CAP_SPIRAM)`）。
   giac 的 `gen`（16 B）、`ref_symbolic`（32 B）、`ref_vecteur`（16 B）、
   `ref_complex`（40 B）等最高频对象全部落在 PSRAM，每次解引用都可能吃 32 B 缓存行缺失。
   内部 SRAM 却闲着 335 KB。
2. **ALLOCSMALL 的四个池（tab11/15/16/36，共 19 968 B）也在 PSRAM**：
   它们紧跟在 `lcd_Ram`（76.8 KB）之后，为满足 `deletefast()` 的"指针落在哪个
   tab 区间"判断必须连续（见 `giac-port-audit.md` §9.5），于是整块
   `s_vram`（76.8 KB + 20 KB）都在 PSRAM。
3. **`DOUBLEVAL` 打开后 giac 的数值路径全是 `double`**。ESP32-S3 的硬件 FPU 只有
   **单精度**，`double` 的加减乘除、比较、转换走 libgcc 软浮点（`__adddf3`/
   `__muldf3`/`__divdf3`/`__fixunsdfsi`…），`sin/cos/exp/log/pow/atan` 等走 newlib
   的双精度软件实现。
4. **tommath 用 31 位 limb（`MP_31BIT`）**：`mp_word = uint64_t`，32×32→64 乘法与
   64/32 除法在 32 位 Xtensa 上没有单条指令，走 libgcc 的 64 位辅助函数；数论
   （`isprime`、`nextprime`、`gcd`、`ifactors`、`inv`/`det` 的精确分数）是热点。

### 1.3 复测方法

新增 `tools/bench_khicas.py`：线性模式下逐条求值，每条跑两遍取较小值；
计时从"回车"开始（不含逐字符键入），串口 10 ms 轮询，结果写
`logs/bench_khicas.json`。截屏另测 3 次。运行：

```bash
python tools/bench_khicas.py --port COM3
```

基线数据（2026-12-16，`logs/bench_khicas.json`）：

| 表达式 | 往返耗时 (ms) | 备注 |
|---|---:|---|
| `2+2` | 111 | 固定开销基线（屏幕重画 + 串口往返） |
| `2^100` / `2^1000` | 159 / 211 | 大整数幂 |
| `evalf(pi)` | 236 | 软 double 解析/打印 |
| `evalf(sin(1))` | 311 | 软 double 三角 |
| `evalf(sqrt(2))` | 333 | |
| `gcd(123456789,987654321)` | 523 | 数论/大整数除法 |
| `isprime(2147483647)` | 587 | 模幂 + Miller-Rabin |
| `expand((x+1)^10 / ^30 / ^50)` | 502 / 608 / 694 | `^50` 结果超出显示阈值返回 Done |
| `factor(x^8-1)` / `factor(x^12-1)` | 449 / 462 | |
| `simplify((x^2-1)/(x-1))` | 638 | |
| `partfrac(1/(x^2-1),x)` | 598 | |
| `solve(x^2-4=0,x)` | 500 | |
| `solve([x+y=3,x-y=1],[x,y])` | 691 | |
| `limit(sin(x)/x,x,0)` | 557 | |
| `sum(k^2,k,1,200)` | 498 | |
| `diff(x^2*sin(x),x)` | 527 | |
| `integrate(1/(1+x^2),x)` | 624 | |
| `integrate(sqrt(1-x^2),x)` | 850 | 修 XLIGHT 裁剪后的不定积分 |
| `integrate(sqrt(1-x^2),x,-1,1)` | 1250 | 本次最重的符号微积分用例 |
| `integrate(sin(x),x,0,pi)` | 653 | |
| `det(2x2 / 3x3)` | 522 / 757 | |
| `inv([[1,2],[3,4]])` | 519 | |
| 截屏（Ctrl-]） | 804 | PNG 3670 B / base64 5082 B |

读法：表中含约 100 ms 固定开销（`2+2` 即 111 ms：屏幕 2D 重画 + 串口结果镜像往返），
扣掉后粗估引擎耗时：`evalf(sin(1))` ≈ 200 ms、`gcd` ≈ 420 ms、`isprime` ≈ 490 ms、
`integrate(sqrt(1-x^2),x,-1,1)` ≈ 1150 ms。典型教学表达式（`2+2`、`1/3+1/6`）都在
~100 ms 档，瓶颈不在 CAS 计算而在固定开销；重负载才暴露 PSRAM 与软浮点问题。

---

## 2. ESP32-S3 硬件能力盘点（哪些能用来加速 CAS，哪些不能）

| 能力 | 规格 | 对 KhiCAS 的价值 |
|---|---|---|
| CPU 核 | 2× Xtensa LX7 @240 MHz，5 级流水，32 位 | 主算力；当前 CAS 只用 core1 单线程 |
| 硬件 FPU | **单精度 float32** 硬件指令（加/减/乘/除/开方/比较/转换） | **有价值**：把 plot 采样、数值求值、数值积分等可选路径改成 `float`；`double` 无硬件加速 |
| 软 double | libgcc / newlib 软件实现 | 当前 `DOUBLEVAL` 所有数值运算都在吃这个开销 |
| LX7 扩展指令 | 128-bit SIMD（"AI" 扩展：16×int8 / 8×int16 乘加等）、MAC16 | **探索性**：适合 16-bit 分块的多项式乘法/卷积、批量点积；giac 现有代码未向量化，收益不确定 |
| 32×32 乘法 | 32 位乘法器（低 32 位），64 位积需辅助序列 | tommath 31 位 limb 依赖 64 位乘除，是数论热点的直接瓶颈 |
| 内部 SRAM | 512 KB（启动后可用 ~335 KB） | **最有价值**：把高频小对象/字形缓存/帧缓存从 PSRAM 搬进来 |
| PSRAM | 8 MB Octal DDR @80 MHz（理论 160 MB/s，实际有效更低） | 大对象仓库（历史、池、lodepng 缓冲）；延迟远高于 SRAM，靠 32 KB DCache 缓冲 |
| Cache | 16 KB ICache / 32 KB DCache，8 路，32 B 行；**可配大到 32 KB / 64 KB** | 调大缓存直接减少 flash XIP 与 PSRAM 缺失；DSRAM 会相应减少（需核算） |
| Flash | 16 MB QIO@80 MHz（配置里有 120 MHz 选项） | 代码 XIP 来源；flash 120 MHz 或把热函数放 IRAM 可减少取指等待 |
| 双核 | Core0 输入/UI，Core1 CAS | 可把屏幕展开/SPI 刷新、PNG 编码挪到 core0 与计算重叠 |
| 加密/哈希 | AES/SHA/RSA/HMAC/RNG/DS 硬件 | 与符号运算无关，仅 TLS/安全启动可用 |
| 其它外设 | USB OTG、LCD SPI、Camera、I2S 等 | 与运算加速无关 |

结论：ESP32-S3 **没有**面向任意精度/符号数学的专用加速器；可落地的加速来自
四件事——**把热数据放进内部 SRAM**（最大头）、**编译选项与缓存/代码摆放**、
**数值路径用硬件单精度 FPU 替代软 double**、**大整数/数论算法改造**。
LX7 的 SIMD 与加密引擎不是即插即用的加速器，列为探索项。

---

## 3. 可落地优化方案（按优先级）

### P0 — 低风险、当天可验证（配置/编译选项）

| 编号 | 措施 | 预期收益 | 风险/注意事项 |
|---|---|---|---|
| A1 | 发布构建关闭 `CONFIG_HEAP_POISONING_COMPREHENSIVE`（保留可开关的调试构建） | giac 每秒成千上万次小分配，投毒要逐字节填充+检查；对整体运算延迟期望 5–15% | 调试时再打开；关闭后 use-after-free 不再当场炸，需保留周期回归（`verify_khicas.py`） |
| A2 | 给 `khicas` 组件（含 tommath）加 `-O3 -fomit-frame-pointer`，其余组件保持 -O2 | 省一个寄存器 + 更多内联/循环展开；大整数与解释器热点期望 5–20% | giac 是 17 万行上游代码、含手写布局/placement new，**必须加 `-fno-strict-aliasing`**，并跑完整 93 项回归；只对 khicas 组件开，避免影响屏幕/串口时序 |
| A3 | 缓存扩容：`CONFIG_ESP32S3_INSTRUCTION_CACHE_32KB=y`、`CONFIG_ESP32S3_DATA_CACHE_64KB=y` | giac 代码 ~1.1 MB、工作集在 PSRAM：ICache 16→32 KB 减少取指缺失；DCache 32→64 KB 对 PSRAM 指针追逐更友好 | 缓存从内部 SRAM 划走 48 KB（可用于堆的 SRAM 从 ~335 KB 降到 ~287 KB）；应用/链接会重新布局，需确认 heap 仍够（见 P1 的容量核算） |
| A4 | 关闭 release 断言：`CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_DISABLE=y` | 少量代码体积/分支收益（<3%） | 调试构建保留断言；收益最小，可只在前三项不达标时再做 |
| A5 | 尝试 Flash 120 MHz（若模组与走线支持：`CONFIG_ESPTOOLPY_FLASHFREQ_120M=y`） | XIP 取指与 rodata 带宽 +50% | 有稳定性风险（部分模组/长走线不支持），需压力跑机；不支持就回退 |

### P1 — 结构性优化：把热数据搬进内部 SRAM（最大收益）

证据：当前 `gen`/`ref_*`/四池/帧缓存/字形缓存全在 PSRAM，而内部 SRAM 空闲约 335 KB；
内核是深度指针追逐的符号图遍历，DCache 只有 32 KB。

| 编号 | 措施 | 预期收益 | 做法与风险 |
|---|---|---|---|
| B1 | **内部 SRAM 热池**：给 `gen`（16 B）与 `ref_symbolic`(32)/`ref_vecteur`(16)/`ref_complex`(40)/`ref_eqwdata`(64) 提供 ~64–96 KB 内部 SRAM 池，满时回退 PSRAM | 典型短表达式的全部图对象都在 SRAM，解引用从 PSRAM 缓存缺失（几十周期/32 B 行）降到 1–2 周期；期望重负载 1.5–3× | 不能只改 `heap_caps_malloc` 的 caps：`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` 管的是 `malloc()`，而 `operator new`/`giac_small_alloc` 显式传了 `MALLOC_CAP_SPIRAM`。做法：在 `khicas_stubs.cc` 里先尝试内部空闲堆（`heap_caps_malloc(n, MALLOC_CAP_INTERNAL)`，按阈值留 32–64 KB 余量），失败再回退 PSRAM；或更可控地实现定长 free-list（16/32/40/64 B 类）。**必须**保持 `deletefast()` 的区间判定：新池若独立分配，不能干扰 tab11..tab36；按大小直接走自己的 free-list，字符串等其它对象仍走原路。回归：93 项 + 长会话 + 截图（lodepng 临时缓冲） |
| B2 | **四个 glyph/ALLOCSMALL 池（19 968 B）移内部 SRAM**；进一步把 `s_vram`（76.8 KB 帧缓存 + 20 KB 尾）整块移内部 SRAM | 池是每个 `gen` 的第一站；帧缓存是屏幕重画每次读写的 76.8 KB。移入后屏幕重画明显变快，CAS 分配同样受惠 | 连续性约束（§9.5）：必须仍是一块连续内存；`ce_screen.c` 的 `s_vram = heap_caps_malloc(..., MALLOC_CAP_SPIRAM)` 改成优先内部（需 ~97 KB 连续），失败回退 PSRAM；同时把 `s_band`（16 行 ×320×2 = 10 KB）也放内部（SPI DMA 要求 DMA 能力内存，内部天然满足）。容量核算：335 KB 空闲 − 97 KB ≈ 238 KB，再减去 B1 的 64–96 KB 与 A3 的缓存扩容，需留 ≥64 KB 给任务栈/串口/lodepng，**建议先做 B1 并实测最小空闲堆**，再决定帧缓存迁移比例（可只迁池，或只迁帧缓存） |
| B3 | 串口/结果镜像输出减负（可选） | 典型表达式 100 ms 固定开销里，屏幕同步重画占相当部分；把 `sync_screen()` 的调色板展开 + SPI 刷新改到 core0 的独立显示任务（或 DMA 异步），CAS 任务算完即可继续 | 需加 16 行 band 双缓冲与队列深度 1 的"只画最新帧"语义；避免与输入任务同时写 `s_vram`（现有互斥量只在输出，需扩到帧缓冲） |

### P2 — 数值路径：用硬件单精度 FPU 替代软 double

现状：`evalf(pi)`/`evalf(sin(1))` 各约 130–200 ms 引擎时间，`plot()` 每个采样点都在算
`evalf`；`DOUBLEVAL` 下每一步 double 运算都是 libgcc 调用。S3 有硬件 float32 FPU。

| 编号 | 措施 | 预期收益 | 风险/注意事项 |
|---|---|---|---|
| C1 | 给数值采样热点（`plot` 曲线 150 点、数值积分/求根初值、`evalf` 的 `sin/cos/tan/exp/log/sqrt/pow` 包装）加 **float32 快路径**：`sinf/cosf/tanf/expf/logf/powf/sqrtf` 是 newlib 单精度实现且吃硬件 FPU；结果转回 double | 单点数值求值期望 2–5×；`plot(sin(x))` 类操作从秒级降到百毫秒级 | 精度只有 ~7 位有效数字，只用于**显示/采样/探路**；符号求值、精确比较仍走 double。要防止 giac 的精确性判定（如 `evalf` 结果判零、区间分支）被单精度噪声影响——用"明显非零/online 阈值"门控，不直接替换 `evalf` 核心 |
| C2 | 数值常量与 `double` 转换：先把高频 `atof/strtod`、`gen` 构造中的 double 运算局部化；评估 `-fno-math-errno`、`-fno-trapping-math`（避免为 errno 走慢路径） | 小幅（5–10%） | 不改 `-ffast-math`（会破坏 giac 对 NaN/Inf 与精确比较的假设） |
| C3 | 评估 `long double` 使用点（若代码里有 80/128 位软浮点） | 未知，需先 grep 热点 | 先测量再动 |

### P3 — 大整数 / 数论算法（`isprime`、`gcd`、`ifactors`、矩阵精确分数）

实测线索：`gcd(123456789,987654321)` ≈ 420 ms、`isprime(2147483647)` ≈ 490 ms，
而 `2^1000` 的整数幂只要 ~100 ms——经典瓶颈在**64 位除法**（`__udivdi3`/`__umoddi3`）。

| 编号 | 措施 | 预期收益 | 风险/注意事项 |
|---|---|---|---|
| D1 | 基准对比 limb 宽度：`MP_31BIT`（64 位中间量，软 64 位乘除）vs `MP_16BIT`（32 位中间量，16×16→32 硬件乘、32/16 硬件除，limb 数 ×2）在 S3 上的实测 | 若除法主导，16 位可能反超；若乘法主导，31 位更快。**先测再定** | 改动只是编译宏 + 确认 `kifactor.cc` 的 `b > 0xffff` 守卫与打印路径；需重跑全部数论/矩阵回归 |
| D2 | 给 tommath 的 `s_mp_mul_digs`（31 位 limb 的 32×32→64 积）写 Xtensa 内联汇编/内置函数（若 LX7 有高 32 位乘法指令或 `mulda` 系列），或用 `__builtin_umulll_overflow`/拆半乘（16 位乘）避免 `__muldi3` 调用 | 大整数乘法 2–4× | 需确认 S3 指令集可用项（查 `xtensa-esp32s3-elf-gcc` 的 `-dA` 输出/xtensa 手册）；保持 C 回退路径 |
| D3 | `gcd`：换成二进制 GCD/Lehmer，避免大数取模（每次 `mp_mod` 都是一次除法） | `gcd` 从 420 ms 级降到 <50 ms（数轮迭代内） | 只影响 `gcd`/`lcm` 与化简时的公因子提取；用有理数/矩阵回归校验 |
| D4 | 素性/分解：小素数试除表 + Miller-Rabin 的模幂用 Barrett/Montgomery 归约（乘法代替除法） | `isprime`/`nextprime`/`ifactors` 3–10× | tommath 已有 `mp_exptmod`（平方-乘 + 除法归约）；Montgomery 需新增奇数模路径；先在 host 验证再上板 |
| D5 | 矩阵精确运算（`inv`/`det` 用分数或 Bareiss）：减少中间分数爆炸产生的 `mp_gcd` 调用 | `det 3x3`/`inv` 2–3× | 改动 giac 核心算法风险高，可作为 P3 末尾可选项 |

### P4 — 代码摆放与构建链路（中等收益，注意回归成本）

| 编号 | 措施 | 预期收益 | 风险/注意事项 |
|---|---|---|---|
| E1 | 热函数放 IRAM：`kgen.cc` 的池分配/释放与 `gen` 构造析构、`kdisplay.cc`、`input_parser.cc`、tommath 的 `s_mp_mul_digs/s_mp_div` 用 `IRAM_ATTR` 或 link 脚本段 `.iram1.text` | 消除 flash XIP 取指等待；期望 5–15% | 代码进 IRAM 占内部 SRAM（预算 ~32–64 KB），会挤压 P1 的堆；配合 A3 一起核算 |
| E2 | 组件级 LTO（`-flto` + 链接 `-flto`） | 跨文件内联 giac 小函数（`gen` 运算、访问器）；期望 5–15% | 上游代码含手写别名/placement new（`alias_gen` 等），LTO 更激进优化可能暴露 UB；需 `-fno-strict-aliasing` 并全量回归；编译时间变长 |
| E3 | `-Os` 对比（若 P1 后堆吃紧）：只对 khicas 用 `-Os`，换回 IRAM/SRAM 余量 | 负收益换空间，仅在内存不足时用 | 当前不改 |

### P5 — 探索项（先做小实验，不进入主路径）

1. **LX7 128-bit SIMD（ESP32-S3 AI 扩展）**：`ee.*` 指令可做 8×int16 或 16×int8 乘加。
   可尝试把多项式乘法/大整数按 16 位分块用 SIMD 乘加（类似 Kronecker 分块），
   或用 MAC16 加速 `det`/矩阵乘的整数点积。giac 数据结构分散、控制流重，
   初期只建议写独立微基准验证峰值，不直接改 `kexpand`。
2. **`plot` 采样整条移到 core0**：当前绘图在主任务里逐点求值；若未来引入独立
   输入/刷新任务，采样可以并行（不改引擎，只改调用方）。
3. **固件裁剪**：`WITH_*` 里未使用的模块（`WITH_UNITS/WITH_LAPLACE/WITH_DESOLVE/WITH_PLOT` 等）
   与未用函数段 `--gc-sections`（IDF 默认已开）再核对，减小映像、改善 ICache 命中。
4. **lodepng 截图提速**：当前 0.80 s 里 PNG 编码（lodepng 压缩级别/过滤策略）占大头；
   可改用 `LAC_NO` / 只做 palette+RLE 的极简编码或降低压缩级别，换取 <300 ms 截屏（体积仍远小于 raw）。

---

## 4. 推荐执行顺序与验收标准

1. **先测 P0（A1/A2/A3）**：每项单独改、`idf build && idf -p COM3 flash`，跑
   `tools/bench_khicas.py --port COM3` 与 `tools/verify_khicas.py --port COM3`
   （93/93 必须保持）。记录 `logs/bench_khicas.json` 新旧对比。
2. **再做 P1-B1（内部热池）**：先加"内部堆最小保留量 64 KB"的保护与 PSRAM 回退，
   测 `bench` 与连续 100 次求值后 `heap_caps_get_free_size(MALLOC_CAP_INTERNAL)`
   的最小值；确认不出 OOM 后再评估 B2（帧缓存/字形池迁移）。
3. **P2-C1** 用 `plot(sin(x))` 与 `evalf(sin(1))` 单独基准验证 float32 快路径。
4. **P3-D1/D3** 先在 host（MSYS2 gcc）验证算法正确性，再上板对比；D2/D4 视
   D1 结果决定投入。
5. **每项优化独立提交**，避免多项叠加后无法归因；回归底线是 93 项全通过 + 长会话
   （`S=1..9` 保存/恢复）+ 10 次截屏成功。

### 附：验收记录模板

| 优化项 | 构建 | `2+2` ms | `evalf(sin(1))` ms | `gcd` ms | `isprime` ms | `integrate sqrt` ms | verify |
|---|---|---:|---:|---:|---:|---:|---|
| 基线 2026-12-16 | default | 111 | 311 | 523 | 587 | 1250 | 93/93 |
| A1 | | | | | | | |
| A2 | | | | | | | |
| A3 | | | | | | | |
| B1 | | | | | | | |

（新记录写回 `logs/bench_khicas.json`，并在 `AGENTS.md` 履历里记一行结论。）
