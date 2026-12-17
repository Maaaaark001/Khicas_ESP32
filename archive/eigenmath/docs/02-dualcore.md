# 02 · 双核与任务模型

> 一句话：**Core 1 只跑 CAS，Core 0 跑一切其它事**；两者之间只有一个深度为 1 的队列和一个取消标志。

## 1. 为什么必须分核

| 事实 | 数据来源 |
|---|---|
| 一次"中等"计算在 PC 上要 10–100 ms | `host/bench/typical.txt` 全跑完 < 1 s |
| `selftest` 在 PC 上 6.4 s | 实测；S3 单核估算 40–70 s |
| 引擎是**完全同步**的递归求值，中途不会让出 CPU | `eval_nib()` 是普通递归，没有 yield |
| 引擎**不可重入**：一个符号表、一个原子池、一个求值栈 | `globals.c` |

结论：把引擎放在 UI 核上，一次长计算会让屏幕冻住几十秒，触摸/按键全无响应。
放另一个核，UI 至少能刷新"计算中…"并响应取消键。

## 2. 任务布局

| 核 | 任务 | 栈 | 优先级 | 说明 |
|---|---|---|---|---|
| Core 0 | `console` | 6 KB | 3 | 串口 REPL（板到手后的唯一入口，长期保留为调试口） |
| Core 0 | `ui`（M2 之后） | 8 KB | 5 | LVGL 或自绘，20 Hz |
| Core 0 | `idf` 系统任务 | — | — | WiFi/BT 关闭后基本空闲 |
| **Core 1** | **`cas`** | **32 KB** | **5** | 唯一跑引擎的任务，独占 |

```c
xTaskCreatePinnedToCore(worker, "cas", 32768, NULL, 5, NULL, 1);   // firmware/main/cas_service.c
xTaskCreatePinnedToCore(console_task, "console", 6144, NULL, 3, NULL, 0);
```

### 为什么 worker 栈给 32 KB

引擎的递归深度：`max_eval_level` 实测 selftest 24、misctest 23、demotest 29。
但那是**引擎自己数的层数**，每层对应的 C 栈帧包含 `eval_nib`、`eval_*` 分派、
`push`/`pop` 以及可能的 `fmt` 递归。按每层 ~300 B 估算约 9 KB，留 3 倍余量取 32 KB。
（板上实测后会写回本节；可用 `uxTaskGetStackHighWaterMark` 读。）

### 板上实测（2026-12-11）

- 栈 32768 B：空闲 1832 B，常用负载峰值 ~2.9 KB；30 层嵌套 `sin(sin(...))` + 40 层括号实测
  **8840 B used（23928 B free）**。→ 32 KB 保留，8 KB 会太紧。
- 服务层两处接线只有上板才暴露：`cas_out_set_sink()` 未调用（引擎排版结果没进结果缓冲）、
  `cas_service_set_callback()` 未调用（结果算完从不打印）。都在 `firmware/main/` 修，`cas_core` 未动。
- 18 条 bench 全部 ok、引擎内合计 296 ms；设备输出与宿主机逐字节一致。

## 3. 协议

```c
// firmware/main/cas_service.h
typedef enum { CAS_OK, CAS_ERROR, CAS_CANCELLED, CAS_TIMEOUT } cas_status_t;

typedef struct {
    cas_status_t status;
    const char  *text;        // 排版后的 UTF-8 文本（box-drawing + 上下标）
    size_t       len;
    uint32_t     elapsed_ms;
    int          live_atoms;  // GC 后的真实存活量
    int          peak_atoms;
} cas_result_t;

uint32_t cas_service_submit(const char *expr, uint32_t timeout_ms); // 0 = 忙
bool     cas_service_cancel(void);
bool     cas_service_wait(uint32_t timeout_ms);
```

### 队列深度 = 1，不是设计缺陷

引擎不可重入，并发第二个请求只能排队等。排队带来的是"用户以为按了没反应"，
所以**直接拒绝**（`submit` 返回 0），由 UI 提示"正在计算，按 ESC 取消"。
比静默排队更诚实，也避免了输入缓冲无限增长。

### 结果怎么回到 UI

两种都支持，二选一：

- **回调**（`cas_service_set_callback`）：在 worker 任务里执行。串口 REPL 用这个，
  因为 `printf` 是线程安全的。**注意：回调里不能调用 LVGL**。
- **信号量**（`cas_service_wait`）：UI 任务自己等 `s_done`，然后读
  `cas_service_last()`。M2 的 UI 用这个，因为 LVGL 只能在 UI 任务里改。

结果缓冲区由服务持有（`s_out`，PSRAM，上限 64 KB），**下次提交前一直有效**。
UI 要在提交前把需要的内容拷走。

## 4. 取消机制（这是整个设计里最值钱的部分）

上游已经内置了 `interrupt` 标志，`eval_nib()` 每一步都检查它。
我们只做了两件事（`tools/patch_core.py` 的 `patch_eval_poll`）：

```c
// eval.c, eval_nib()
if (cas_port_interrupt_pending()) {
    interrupt = 1;
    stopf("interrupt");
}
```

`stopf()` 走 `longjmp` 回到 `run()` 里的 `setjmp`，于是**整个表达式被干净地放弃**，
原子池由下一次 GC 回收，不泄漏、不需要重启。

实测：取消一个 `sum(k,1,100000,k^2)` 级别的长计算，响应在**毫秒级**（下一个求值步）。

2026-12-11 板上实测：`sum(k,1,20000,k^3)` 跑 1.0 s 时按 Ctrl-C，得到
`[cancelled, 1000 ms, 0 atoms]`，紧接着 `2+2` 返回 4，引擎干净恢复。
引擎内部把取消走错误通道报 `Stop: interrupt`；`cas_service.c` 现在无条件把 pending interrupt
映射成 `CAS_CANCELLED`（否则第一版会返回 `CAS_ERROR`）。`stopf()` 先调 `print_trace(RED)`，
所以取消会先回显正在求值的表达式再打 `Stop: interrupt` —— 预期行为，不是重复回显。

## 5. 三类错误的分层处理

| 错误类型 | 触发点 | 处理 |
|---|---|---|
| **可恢复**（语法错、定义域错、`Stop:`） | `stopf()` | 引擎自己的 setjmp 接住，返回 `CAS_ERROR`，池状态干净 |
| **不可恢复**（池满、malloc 失败、栈溢出） | `abortf()` | 服务的 `cas_abort_hook` + 自己的 `setjmp` 接住，返回 `CAS_ERROR` |
| **用户取消** | `cas_port_interrupt_raise()` | `CAS_CANCELLED` |

`abortf()` 的落点 `s_abort_jmp` 在 **worker 任务栈**上，而不是引擎的 `run()` 帧里——
因为 `alloc_block()` 里的 `stopf()` 发生在 `run()` 的 setjmp **之前**（符号表构建期）或
递归深处，不能假设那个帧还在。

## 6. 看门狗

CAS worker **不喂** `esp_task_wdt`（长计算是正常状态，喂了也说明不了健康）。
兜底靠两件事：用户可取消 + `submit` 时给的超时。UI 任务正常喂 WDT，
这样"UI 卡死"仍然能被复位，而"计算很慢"不会。

2026-12-11 板上发现：CAS worker 独占 CPU1 且永不主动让出，IDLE1 会每 5 s 触发 task WDT，
打印 `E task_wdt: - IDLE1 (CPU 1)` 和 backtrace。`CONFIG_ESP_TASK_WDT_PANIC` 未开，只打印
不复位，但会刷屏。修法：`CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1=n`（`firmware/sdkconfig` +
`sdkconfig.defaults`），CPU0 的 idle watchdog 保留，UI 冻住仍能被抓。153 s bignum 实测 0 条
`task_wdt`。

## 7. 后续要做的

- [x] 板上实测 worker 栈高水位，把 32 KB 调准（`uxTaskGetStackHighWaterMark`）
- [x] 板上实测 `2^1000`、`d(sin(x),x)`、`defint(exp(-x^2),x,0,inf)` 的耗时，写回 AGENTS.md
- [ ] 结果超过一屏时，UI 只取排版网格的前 N 行（现在服务会把整段都排出来）
- [ ] 中断里也能取消：`cas_port_interrupt_raise()` 是 `volatile int`，可从任意任务调用
- [x] 超时执行已板上验证：`:timeout 300` 下 `sum(k,1,20000,k^3)` 返回
  `[timeout, 489 ms, 2198 atoms]`；`:timeout 0` 后 `2+2` 返回 4。300→489 ms 的超调是因为
  中断只在 `eval_nib` 轮询，**按软上限**看待。机制：`cas_service_submit(expr, timeout_ms)` 用
  one-shot `esp_timer`，到期 raise engine interrupt → `CAS_TIMEOUT`；用户取消仍 `CAS_CANCELLED`；
  `s_busy` 忽略晚到；`:timeout [ms]` 设默认值（0 = 无期限，交互 REPL 默认 0）
- [ ] 真 OOM 后复位池（设备现在只能 `:reboot`；host 小池测试也显示池会保持耗尽）

## 8. DEG/RAD 角度模式（2026-12-11）

模式 API（`firmware/components/cas_port/include/cas_port.h`，实现 `cas_port/cas_runtime.c`，平台无关）：

```c
enum { CAS_ANGLE_RAD, CAS_ANGLE_DEG };   // 默认 RAD
void cas_angle_mode_set(int mode);
int  cas_angle_mode_get(void);
```

REPL：`firmware/main/console.c` 新增 `:deg` / `:rad`（打印 `angle mode : DEG/RAD`），`:help` 与启动横幅都显示当前模式。host runner：`--deg` 标志 / `CAS_ANGLE_MODE=deg` 环境变量。

引擎补丁（`tools/patch_core.py` 规则 `patch_angle_mode`，幂等）：

- `eval_sin.c` / `eval_cos.c` / `eval_tan.c` 的 eval 包装器：DEG 下把**求值后的参数**乘 `pi/180`（符号化：`push_rational(1,180); multiply(); push_symbol(PI); multiply();`，double 走数值 `* M_PI/180`）再交给 `sinfunc/cosfunc/tanfunc` —— `sin(30)` → `sin(pi/6)` → `1/2`，精确。
- `eval_arcsin.c` / `eval_arccos.c` / `eval_arctan.c`：求值后乘 `180/pi`（`push_rational(180,1); push_symbol(PI); divide(); multiply();`）—— `asin(1/2)` → `30`。
- `dsin/dcos/dtan`（`eval_derivative.c`）**不加分支**：`eval_derivative` 在分派前对整个节点求值，参数到达时已换算成弧度，`d(sin(x),x)` 在 DEG 自动给出 `(π/180) cos(x)`。旧分支由规则剥除（重跑打印 `restored dsin/dcos/dtan`）。
- 双曲函数（sinh/cosh/tanh）与反双曲不动。

实测（host 48×8192 池，`host/bench/deg_cases.txt`）：

| 表达式 | DEG | RAD |
|---|---|---|
| `sin(30)` | 1/2 | sin(30) |
| `cos(60)` | 1/2 | cos(60) |
| `tan(45)` | 1 | tan(45) |
| `asin(1/2)` | 30 | 1/6 π |
| `acos(1/2)` | 60 | 1/3 π |
| `atan(1)` | 45 | 1/4 π |
| `sin(pi/6)` | 1/2 | 1/2 |
| `d(sin(x),x)` | (π/180) cos(x) | cos(x) |
| `defint(sin(x),x,0,pi/2)` | ≈1.14×10⁻⁷（仍按弧度域积分） | 1 |

回归：`typical.txt` RAD **0 Stop**、DEG **0 Stop**。固件 `idf build` 通过，`calc.bin` = 0x5a300 = **369 408 B**（4 MB 分区用 9%，0x3a5d00 空闲）。

已知限制：定积分仍按弧度域积分（DEG 下 `defint(sin(x),x,0,π/2)` ≈ 1.1e-7 而非 1）；积分表匹配在 DEG 下对 `sin(a x)` 模式失效（`integral(sin(2x),x)` 不查表，走符号路径），后续可给积分表加 DEG 感知。
