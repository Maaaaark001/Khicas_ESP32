# 手持 CAS 计算器 — 项目规划

> 状态：**M0 完成**（固件 S3 编译通过，宿主机回归通过）· 最后更新 2026-12-10
> 后续：M1 板到手后上板验证。详见 `docs/01-porting.md`、`02-dualcore.md`、`03-ui.md`。
> 目标硬件：**ESP32-S3 N16R8**（16 MB Flash + 8 MB Octal PSRAM，双核 Xtensa LX7 @240 MHz）
> CAS 内核：**Eigenmath**（C 版，`eigenmath-main/src`，18 110 行 / 122 个编译单元）

---

## 1. 产品目标

一台**离线手持 CAS 计算器**：输入数学表达式，得到符号化/数值化结果，结果按二维数学排版
（分式、根号、上下标、矩阵）显示在屏幕上。核心能力沿用 Eigenmath：

| 能力 | 说明 |
|---|---|
| 精确算术 | 任意精度整数/有理数（bignum，32-bit limb），`2^1000`、`1/3+1/6` |
| 符号运算 | 展开、因式分解、通分、化简、代入、用户函数定义 |
| 微积分 | 求导 `d()`、定积分 `defint()`（积分表 + 规则）、Taylor、极限类模板函数 |
| 线性代数 | 矩阵乘/逆/行列式/特征值/特征向量/秩/迹、张量缩并 |
| 数值 | 双精度求值 `float()`、求根 `nroots()`、统计分布（erf/incbeta/tdist…） |
| 输出 | `fmt.c` 二维文本排版（box-drawing + 上标/下标），可直接映射到屏幕字形 |

**非目标（第一版）**：函数绘图、单位换算、联网、程序化编程（脚本语言保留但不做编辑器）。

---

## 2. 硬件基线（N16R8 模组）

| 资源 | 容量 | 用途规划 |
|---|---|---|
| Flash 16 MB | 代码 + 资源 | 应用分区 4 MB 起，其余留 littlefs（字体/位图/脚本/用户变量）与 OTA |
| PSRAM 8 MB (Octal, 80 MHz) | CAS 堆 | 原子块池（atom pool）、bignum、张量、输出缓冲 |
| SRAM 512 KB | 内部 | 任务栈、UI 帧缓冲、DMA、IDF 自身 |
| CPU | 2 × LX7 @240 MHz | Core0：系统/UI；Core1：CAS 计算 |
| 外设 | USB-Serial-JTAG、SPI2/3、I2C、LEDC、RMT、ADC | 屏幕(SPI)、键盘(矩阵/I2C)、背光 PWM、电池 ADC |

> 与 PC 的算力差距：PC 上 `selftest` 用 gcc -O2 约 7.0 s，S3 单核估算 **40–70 s**
> （整数运算为主，bignum 受 32-bit limb 影响小）。因此**必须可取消**，见 §4。

---

## 3. 软件架构

```
┌──────────────────────────────────────────────┐
│ app/          应用层：开机、电源、设置、文件    │
├──────────────────────────────────────────────┤
│ ui/           屏幕与键盘：LVGL 或自绘           │
│               ├─ 输入行（线性表达式编辑）       │
│               └─ 结果视图（二维排版渲染）       │
├──────────────────────────────────────────────┤
│ cas_service/  任务封装：请求队列、取消、超时     │
├──────────────────────────────────────────────┤
│ cas_port/     平台适配（唯一与 Eigenmath 耦合处）│
│               ├─ port_alloc.c   PSRAM 分配器    │
│               ├─ port_output.c  结果回调         │
│               ├─ port_time.c    计时/随机        │
│               └─ port_file.c    只读脚本         │
├──────────────────────────────────────────────┤
│ cas_core/     Eigenmath 源码（尽量不改，仅裁剪） │
└──────────────────────────────────────────────┘
```

**原则**：`cas_core` 保持与上游可对比（每个改动都在 `docs/01-porting.md` 记录 diff 理由），
平台能力全部通过 `cas_port` 注入；这样 PC 端仍可用同一份代码跑回归。

---

## 4. 双核工作方案

| 核 | 职责 | 任务 | 优先级 |
|---|---|---|---|
| Core 0 | 系统、UI、输入、显示刷新、看门狗 | `ui_task` (20 Hz 刷新) | 5 |
| Core 1 | CAS 计算 | `cas_worker`（独占，一次一个作业） | 10 |

**协议**（`cas_service.h`）：

```c
typedef struct {
    const char *expr;        // 输入表达式（UTF-8，已由键盘组装）
    uint32_t    req_id;
    uint32_t    timeout_ms;  // 0 = 不限
} cas_request_t;

typedef struct {
    uint32_t req_id;
    cas_status_t status;     // OK / ERROR / CANCELLED / TIMEOUT
    const char  *text;       // 排版后的文本（含 box-drawing 字符）
    size_t       len;
    uint32_t     elapsed_ms;
} cas_result_t;
```

- UI 线程 `cas_submit()` → 队列 → worker 唤醒 → 计算 → 结果经回调/队列回 UI。
- **取消**：Eigenmath 自带 `interrupt` 标志，`eval_nib()` 每步检查
  （`src/eval.c:46`），UI 长按 ESC 时置位即可中止，`longjmp` 回到 `run()` 的 setjmp 点。
- **看门狗**：worker 在长循环里喂 `esp_task_wdt`（或对 CAS 任务关闭 WDT，靠取消+超时兜底）。
- **栈**：CAS 递归深度实测 `max_eval_level` ≤ 29（selftest/demotest），但**表达式树递归
  的 C 栈用量**才是关键 —— 第一阶段给 worker **32 KB 栈**（放内部 SRAM），实测后再调。

---

## 5. 内存预算（已在 PC 上实测）

| 指标 | 实测值 | 含义 |
|---|---|---|
| `max_tos`（求值栈深度） | 252（selftest）/ **4420**（demotest 张量缩并） | 栈指针数组，非原子数 |
| `max_eval_level` | 24 / **29** | C 递归深度上界 |
| 原子结构体大小 | 24 B（64-bit） | S3 上 20 B（指针 4 B） |
| selftest 峰值活跃原子 | 585 k ≈ **13.4 MB** | 默认 GC 阈值下 |
| demotest 峰值活跃原子 | 7.35 M ≈ **168 MB** | `contract(T,...)` 张量爆炸 |
| GC 阈值下调后 | 块数 59（selftest）、735（demotest） | 频繁 GC 换内存 |

**结论**：
1. 原子池必须放 **PSRAM**，池容量按 ~6 MB 设计（≈ 300 k 原子 × 20 B），
   超出即触发 GC，再超出报 "out of memory"（引擎已有该路径）。
2. 张量类重负载（`contract`、`eigenvec`）在 S3 上要**限制规模**并给出友好报错。
3. `STACKSIZE`（默认 100 000 指针 = 400 KB）**必须改为运行时分配**，否则链接期就超 SRAM。
4. GC 阈值改为按 **PSRAM 池容量**的比例触发（默认 `MAXBLOCKS*BLOCKSIZE/10` 不适用）。

---

## 6. 裁剪策略

| 项 | 处理 | 理由 |
|---|---|---|
| `js/`（JS 引擎、index.html、SVG 绘图） | **删除/不移植** | 浏览器专用，3 MB+ |
| `xcode/`（macOS GUI、绘图、字体位图） | **不移植** | 依赖 AppKit |
| `doc/*.tex`、`tools/*.c` | 不参与构建 | 文档/宿主工具 |
| `draw`（`eval_draw`） | 保留空实现 | 命令行版本就是空壳 |
| `run("file")` | 保留但走 port_file（littlefs 只读） | 用户脚本/演示 |
| `clock()`、`rand()` | 走 port_time | 需要可复现随机 |
| 积分表（`eval_integral.c` 32 KB） | **保留** | CAS 核心价值 |
| `eval_eigenvec.c`、`eval_nroots.c` | 保留，加规模上限 | 内存风险点 |

---

## 7. 里程碑

| 里程碑 | 内容 | 验收 |
|---|---|---|
| **M0** 前期（今天）✅ | 规划、AGENTS.md、宿主机基线测量、ESP-IDF 骨架、移植层、S3 编译通过、双核服务骨架 | **已完成**：`calc.bin` 361 680 B；宿主机 `typical.txt` 0 Stop；上游套件在大池下 0 Stop |
| M1 板到手 | 串口/USB 上板运行，REPL 输入输出；实测耗时与内存 | `2^1000`、`d(sin(x),x)` 在板上出结果 |
| M2 屏幕 | SPI 屏点亮，二维排版渲染（先等宽文本，再字形定位） | 分式/根号在屏上正确显示 |
| M3 键盘 | 矩阵扫描 + 层（shift/alpha），输入行编辑 | 不用串口即可完成一次 CAS 运算 |
| M4 电源/外壳 | 锂电、充电、低功耗待机、外壳 3D 打印 | 断电续航 ≥ 8 h 待机 |
| M5 集成 PCBA | 原理图/PCB、BOM、打样、贴片 | 单板全功能 |

---

## 8. 主要风险

| 风险 | 影响 | 缓解 |
|---|---|---|
| PSRAM 访问延迟（Octal 80 MHz ≈ 20–40 ns/随机访问） | CAS 慢 2–4× | 原子池用 PSRAM 但**热数据（栈、当前表达式）**尽量在内部 SRAM；关键路径可缓存 |
| 大张量/大整数耗尽内存 | 崩溃或报错 | 池上限 + 规模检查 + 友好错误文案 |
| C 栈溢出（递归 + 深表达式） | 崩溃 | worker 独立 32 KB 栈 + 实测调整 + `max_eval_level` 上限 |
| 二维排版字库（box-drawing + 数学字形） | 显示错位 | 先做等宽文本渲染，再上 CJK/数学字体子集 |
| 键盘布局与输入法 | 可用性 | 参考 TI-84/HP Prime 布局，模板化按键层 |

---

## 9. 目录结构（本仓库）

```
Calc/
├─ AGENTS.md              # 工作履历（必读）
├─ docs/
│  ├─ 00-plan.md          # 本文件
│  ├─ 01-porting.md       # 移植记录（每处改动的原因）
│  ├─ 02-dualcore.md      # 双核与任务模型
│  ├─ 03-ui.md            # 屏幕/键盘/排版设计
│  └─ research/           # 硬件调研报告
├─ firmware/              # ESP-IDF 工程（esp32s3）
│  ├─ CMakeLists.txt
│  ├─ sdkconfig.defaults
│  ├─ main/
│  ├─ components/cas_core/    # Eigenmath（裁剪后）
│  └─ components/cas_port/    # 平台适配
└─ eigenmath-main/        # 上游原始代码（只读参考，不改）
```
