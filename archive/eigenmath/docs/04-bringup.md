# 04 · 首次上板记录

> 2026-12-11，ESP32-S3 N16R8 首次上板。目标是把 M0 的 `calc.bin` 跑起来，确认 REPL、双核队列和 PSRAM 原子池在真实硬件上工作。
> 结论：**M1 完成**——原生 USB 烧写通过（COM3，VID 303A:PID 1001），18 条 bench 全部 ok，输出与宿主机逐字节一致。

## 1. 硬件与配置

| 项 | 值 |
|---|---|
| 开发板 | ESP32-S3 N16R8 |
| Flash / PSRAM | 16 MB flash / 8 MB octal PSRAM @ 80 MHz |
| CPU | 240 MHz |
| app | 361 680 B（factory 分区 4 MB） |
| 原子池 | 48 blocks × 8192 atoms = 393 216 atoms = 6.00 MB |
| GC 阈值 | 39 321 atoms（池的 10%） |
| 串口 | 原生 USB-Serial-JTAG，COM3，VID 303A:PID 1001；UART0 未接 |

## 2. Console 架构

### 2.1 两路输入，一个任务

`firmware/main/console.c` 的 `console_task` 在 Core 0 上轮询两个输入通道：

| 通道 | 硬件 | 读取方式 |
|---|---|---|
| UART0 | GPIO43/44（开发板 USB-UART 桥），115200 | `uart_read_bytes(..., 10 ms)` |
| USB-Serial-JTAG | 原生 USB 口 | `usb_serial_jtag_read_bytes()`，驱动 RX 环形缓冲 1024 B |

输出同时走两路：UART0 是 primary console，USB-Serial-JTAG 是 secondary console
（`CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG`），所以 `printf` / `ESP_LOG` 在两边都能看到。

### 2.2 flush 修复

USB 上的 ROM console writer 只在遇到 `\n` 时把 TX FIFO 推给主机。`"\n\x1e> "` 这样的提示会留在 FIFO 里，
直到下一行才出现。`console.c` 的 `flush_out()`：

```c
static void flush_out(void)
{
    fflush(stdout);
    usb_serial_jtag_ll_txfifo_flush();
}
```

`prompt()` 和每次 `feed()` 结尾都调用它，所以提示符和回显能立刻到主机。

### 2.3 输入为什么不用 `/dev/secondary`

先试过 `open("/dev/secondary")` + `read()`：open 成功，看似正确，但主机→设备写入会超时
（pyserial `SerialTimeoutException`）。原因是这种配置下没有东西 drain/arm USB-Serial-JTAG 接收器。
改成 `usb_serial_jtag_driver_install()`（RX 1024 B 环形缓冲）+ `usb_serial_jtag_read_bytes()` 后正常；
TX 仍由 ROM writer 负责。

### 2.4 行尾

VFS 的 CRLF 行尾模式会把单独的 `\r` 吞掉（等后续 `\n`），所以脚本发 `\n` 或 `\r\n`，不要只发 `\r`。

### 2.5 提示符标记

每个提示符前都加 ASCII record separator `\x1e`：普通提示是 `\n\x1e> `，续输是 `\x1e.. `。
原因：主机驱动原先按“输出以 `>` 结尾”判断命令结束；渲染结果本身以 `>` 结尾时会误判，拆行后产生假
`Stop: syntax`。`tools/serial_repl.py` 现在等精确的 `\x1e` 标记。

## 3. REPL 命令

| 命令 | 作用 |
|---|---|
| `:mem` | 池/堆/worker 栈统计（committed atoms、live/peak、PSRAM free、stack free） |
| `:cancel` | 取消当前求值（等同 Ctrl-C） |
| `:help` | 命令列表 |
| `:gc [N]` | 显示或设置 GC 阈值（atoms） |
| `:timeout [ms]` | 显示或设置每条表达式的默认截止时间（ms，0 = 无期限；交互 REPL 默认 0） |
| `:reboot` | 重启芯片（新池、新符号表） |

其它输入按 CAS 表达式求值。队列深度 1：忙时再提交会打印 `busy - type :cancel first`，不会排队。

多行输入：行尾还有未闭合的 `(` / `[`，或最后一个非空字符是 `= + - * / ^ , ( [ < > !` 时，
REPL 显示 `.. ` 续输提示，下一行用空格拼到当前语句。上游测试文件本来就折行（逐行发会产生 241 条假
`Stop: syntax`）；实测 `T =` 后接 `(1,2,3)` 赋值成功，`T[1]` 返回 1，`2+2` 返回 4。
Ctrl-C 在没有作业运行时清空半行输入并打印 `line cleared`。

## 4. 构建、烧写、跑 bench

```bash
source /c/Espressif/tools/esp-idf-env.sh
cd firmware
idf build
idf -p COM3 flash
```

**用 `idf`，不要用 `idf.py`**：`idf` 是 shell 函数；PATH 上若有 `idf.py`，bash 会把它当 shell 脚本执行，
报 `import: command not found`。

烧写后 REPL 直接跑起来。宿主机用 `tools/serial_repl.py`（pyserial）：

```bash
# 只看 3 秒启动日志
python tools/serial_repl.py --read 3

# 发一条表达式，读 5 秒
python tools/serial_repl.py --send "2+2" --read 5

# 跑完整 bench：逐条发、等上一条结果再发下一条（队列深度 1）
python tools/serial_repl.py --script host/bench/device_bench.txt --settle 1.5
```

`--script` 是同步模式：每行发出去后等精确的 `\x1e` 提示标记，再解析 `[ok,` / `[error,` / `[cancelled,` /
`[timeout,` 状态行；`Stop:` 另行计数。`--settle` 在发第一条前先读指定秒数，避开启动日志。
`--timeout` 是单条超时（默认 120 s）。
`--cancel-after` 可在每条后按秒数发 Ctrl-C，用于取消测试。

Windows 控制台是 GBK；`serial_repl.py` 已强制 stdout UTF-8，否则 `fmt.c` 的框线字符会触发
`UnicodeEncodeError`。

## 5. 实测数据

### 5.1 常用 bench（`host/bench/device_bench.txt`，18 条 = `typical.txt`）

全部 ok。引擎内合计 **296 ms**（不含串口/REPL 开销）。

| # | 表达式 | 引擎 ms |
|---:|---|---:|
| 1 | `212^17` | 1 |
| 2 | `d(sin(x),x)` | 0 |
| 3 | `integral(x^2,x)` | 2 |
| 4 | `defint(x^2,x,0,1)` | 2 |
| 5 | `factor(x^4-1)` | 1 |
| 6 | `expand((x+1)^10)` | 7 |
| 7 | `float(pi)` | 1 |
| 8 | `nroots(x^3-2,x)` | 4 |
| 9 | `det(((1,2,3),(4,5,6),(7,8,10)))` | 1 |
| 10 | `inv(((1,2),(3,4)))` | 2 |
| 11 | `eigenvec(((2,0),(0,3)))` | 1 |
| 12 | `taylor(sin(x),x,0,10)` | 1 |
| 13 | `simplify((x^2-1)/(x-1))` | 56 |
| 14 | `sum(k,1,100,k^2)` | 10 |
| 15 | `2^1000` | 6 |
| 16 | `1/3+1/6` | 1 |
| 17 | `defint(exp(-x^2),x,0,inf)` | 138 |
| 18 | `"done"` | 62 |

第 18 条结果 863 atoms。设备输出与宿主机 runner **18 条逐字节一致**（同一 `fmt.c` 排版，
连上游 `f actor` / `e xpand` 的框线怪癖都一样）。

### 5.2 重负载

| 表达式 | 引擎 ms |
|---|---:|
| `defint(1/(x^4+1),x,0,inf)` | ~310 |
| `defint(exp(-x^2)*cos(x),x,0,inf)` | ~710 |
| `sum(1/k^2,k,1,200)` | ~200 |
| `expand((x+1)^30)` | 71–75 |
| `simplify((x^6-1)/(x-1))` | 52 |
| `nroots(x^5-3*x+1,x)` | 6 |
| `sum(k,1,2000,k^3)` | 339 |
| `sum(k,1,3000,k^2)` | 305 |

### 5.3 栈、池、GC

| 项 | 实测 |
|---|---|
| worker 栈（32 768 B） | 空闲 1 832 B；常用负载峰值 ~2.9 KB；30 层 `sin(sin(...))` + 40 层括号 8 840 B used / 23 928 B free |
| 池提交（启动） | 0 atoms（init 不提交） |
| 池提交（常用 bench） | 2–3 blocks = 0.25–0.5 MB |
| 池提交（stress） | 21 blocks = 2.62 MB；之后 PSRAM free 5 369 KB |
| 池提交序列 | 0 → 16 384 → 32 768 atoms（两次 `expand((x+1)^30)`，2 → 4 块） |
| GC 阈值 A/B | `expand((x+1)^30)`：71 ms @ 39 321 vs 290 ms @ 4 000（4×） |

- **32 KB 栈保留，8 KB 不够**：最坏实测 8 840 B，已超过 8 KB（8 192 B）。
- 上游从不释放块，池高水位会留到本次会话结束；大计算之后的 GC 会变慢。**阈值保持 39 321**。
- 宿主计时注意：`cas_regress.exe` 启动约 7–10 ms，会盖过单条表达式，设备绝对时间才有意义；
  典型 18 条 bench 仅 296 ms，不能按 bignum 的 ~65× 外推。

### 5.4 服务层实测

| 项 | 结果 |
|---|---|
| 取消 | `sum(k,1,20000,k^3)` 跑 1.0 s 时 Ctrl-C → `[cancelled, 1000 ms, 0 atoms]`；紧接着 `2+2` 返回 4 |
| 忙时拒绝 | 2.6 s 求值期间再发一行 → `busy - type :cancel first`；长任务仍完成 |
| 分配器 | 修后 `:mem` 启动 32 KB（只有 `stack[]`），4 块后 581 KB（512 KB atoms + 32 KB stack + `mem[]`） |
| 优雅 OOM | host 小池（4 块 × 256 原子）：`Stop: out of memory`，2 个 stop，exit 1，不崩溃 |
| 超时 | `:timeout 300` 下 `sum(k,1,20000,k^3)` → `[timeout, 489 ms, 2198 atoms]`；`:timeout 0` 后 `2+2` → 4；300→489 ms 超调，按软上限看 |

- **取消状态**：引擎把取消走错误通道报 `Stop: interrupt`，第一版因此返回 `CAS_ERROR`；
  `cas_service.c` 现在无条件把 pending interrupt 映射为 `CAS_CANCELLED`。
- `stopf()` 先调 `print_trace(RED)`，所以取消会先回显正在求值的表达式再打 `Stop: interrupt`；
  这是预期行为，不是重复回显。
- **分配器统计 bug（两个 port）**：`cas_mem_realloc` 加新尺寸但没减旧尺寸，`cas_mem_free` 从不减；
  `cas heap used` 实际是“累计请求字节”。ESP 用 `heap_caps_get_allocated_size()`、host 用 `_msize()` 后精确。
- **OOM 已知缺陷**：池保持耗尽，下一条表达式也会 stop；设备上真 OOM 需 `:reboot` 或未来的池重置。
  记为 open TODO，先不实现。
- **超时已板上验证（软上限）**：`:timeout 300` 下 `sum(k,1,20000,k^3)` 返回
  `[timeout, 489 ms, 2198 atoms]`；`:timeout 0` 后 `2+2` 返回 4。300→489 ms 的超调是因为
  中断只在 `eval_nib` 轮询。机制：one-shot `esp_timer` 到期 raise interrupt → `CAS_TIMEOUT`；
  用户取消仍 `CAS_CANCELLED`；`s_busy` 忽略晚到；`:timeout [ms]` 设默认值（0 = 无期限，交互默认 0）。

### 5.5 长任务与看门狗

153 s 的 `test-bignum` 首次跑时，IDLE1 每 5 s 打印 `E task_wdt: - IDLE1 (CPU 1)` 和 backtrace：
CAS worker 独占 CPU1 且不主动让出。`CONFIG_ESP_TASK_WDT_PANIC` 未开，只打印不复位，但刷屏。
配置 `CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1=n`（`firmware/sdkconfig` + `sdkconfig.defaults`）后，
同一 153 s 运行 **0 条 task_wdt**；CPU0 的 idle watchdog 保留。

`test-bignum`（343×343 的 floor/mod/check，128-bit bignum）实测：host 2.35 s（0 stops）→ device
153.1 s（0 stops，结束时 1261 atoms live），约 **65×** 慢。典型 18 条 bench 仍只有 296 ms，
说明 65× 只适用于 bignum 重负载，不能外推到日常计算。

### 5.6 上游单元测试上板

把上游测试文件拼成 `host/bench/unit_subset.txt`（81 个文件，约 3500 行）在设备上跑：只出现 1 条
`Stop: check`，与 host 完全相同——`check(abs((x,y)) == sqrt(abs(x)^2+abs(y)^2))` 是上游期望问题，
不是移植 bug。多行续输和 `\x1e` 提示标记之前，同一套会跑出 241 条假 `Stop: syntax`。
注意 `test-bignum` 单独就要 153 s，子集不能一次跑完，需分段。

## 6. 结论与遗留

- M1 完成：烧写、REPL、双核、PSRAM 池、取消/统计都在硬件上跑通；每作业超时已在板上验证（软上限，300→489 ms）。
- bignum 重负载 ~65×（2.35 s → 153.1 s），153 s 运行无 task_wdt；上游子集只剩 1 条与 host 相同的 Stop: check。
- 未做：3.2 寸 ST7789 尚未点亮（`docs/03-ui.md`）；真 OOM 后池复位仍是 open TODO。
- `firmware/main/` 的两处接线 bug（`cas_out_set_sink` / `cas_service_set_callback`）已修；`cas_core` 未动。
