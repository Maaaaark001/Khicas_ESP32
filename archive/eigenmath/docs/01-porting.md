# 01 · 移植记录

> 原则：**上游代码能不动就不动**。每一处改动都在这里记录"改了什么、为什么"。
> 全部改动由 `tools/patch_core.py` 幂等生成，重跑不会叠加。
> 上游原件保留在 `eigenmath-main/`，可随时 `diff`。

## 1. 为什么必须改

上游是**桌面命令行程序**，把四个假设写死在了代码里：

| 假设 | 位置 | 在 S3 上的后果 |
|---|---|---|
| `STACKSIZE 100000` 静态数组 | `defs.h:13` / `globals.c` | 100 k × 4 B = **400 KB 静态 .bss**，SRAM 只有 512 KB，链接即失败 |
| `MAXBLOCKS 2000 × BLOCKSIZE 10000` | `defs.h` | 上界 2000 万原子 ≈ **320 MB**，纯 PC 假设 |
| `malloc/free/realloc` 直接调 libc | `alloc.c`、`bignum.c`、`fmt.c` 等 | 无法把 CAS 堆定向到 PSRAM，也无法统计用量 |
| `exit(1)` 处理致命错误 | `alloc.c`、`outbuf.c`、`stack.c`、`symbol.c` | 计算器上 exit = 整机复位，用户丢失全部输入 |

外加：`main.c` 是命令行前端（`run_infile` / `run_stdin`），`readfile.c` 用 `open/lseek/read`，
输出直接 `printf`。这些在嵌入式上都要换成回调。

## 2. 改动清单（`tools/patch_core.py` 生成）

| # | 文件 | 改动 | 理由 |
|---|---|---|---|
| 1 | `defs.h` | 首行加 `#include "cas_port.h"` | 上游 .c 文件**没有 #include**，只能从 defs.h 注入 |
| 2 | `defs.h` | `STACKSIZE/BLOCKSIZE/MAXBLOCKS` → `extern int cas_stacksize/...`，宏改为取变量 | 尺寸在 `cas_runtime_init()` 运行时决定 |
| 3 | `defs.h` | `mem`/`stack` 由数组改为 `extern struct atom **` | 指针表按需分配，不再占静态 RAM |
| 4 | `globals.c` | 删掉两个数组定义 | 定义搬到 `cas_runtime.c` |
| 5 | 全部 `*.c` | `free/malloc/realloc` → `cas_mem_free/alloc/realloc` | 统一走 port，PSRAM + 统计 |
| 6 | `eval.c` | GC 阈值 `MAXBLOCKS*BLOCKSIZE/10` → `cas_gc_threshold` | 上游阈值等于"永不 GC" |
| 7 | `alloc.c` `outbuf.c` `stack.c` `symbol.c` | `exit(1)` → `abortf("out of memory")`；`strdup` → `cas_strdup` | 错误必须能回到调用者，不能杀进程 |
| 8 | `alloc.c` | `alloc_mem` 里 malloc 失败 → `abortf` | 同上；分配失败发生在改状态之前，池仍然一致 |
| 9 | `readfile.c` | 整个文件 → `cas_port_read_file()` | 目标上没有 POSIX 文件 API |
| 10 | `run.c` | `srand(time)` → `srand(cas_port_rand_seed())`；`interrupt` 初值取自 port | 可复现随机 + 取消机制 |
| 11 | `eval.c` (`eval_nib`) | 每步检查 `cas_port_interrupt_pending()` | 上游只检查全局 `interrupt`，没有置位入口 |
| 12 | `gc.c` | 结尾调 `cas_port_gc_done(存活原子数, ...)` | 唯一能知道"真实占用"的时刻，用于内存表 |
| 13 | `main.c` | 整个文件重写为库式 API | 见下 |
| 14 | 新增 `cas_core_info.c` | `cas_atom_bytes()` / `cas_pool_bytes()` / `cas_pool_atoms()` | 应用层拿不到 `struct atom` 的定义，需要查询口 |

### 为什么保留 `display()` 和 `printbuf()` 这两个名字

`prototypes.h` 里声明了它们，而所有 .c 都被强制 `-include prototypes.h`。
删掉名字会触发链接错误（`eval_print.c`、`fmt.c`、`run.c` 都在调）。
所以 `main.c` 里保留同名薄壳，转调 `cas_display()` / `cas_out_write()`。

## 3. 没有改的（有意保留）

- **`fmt.c` 二维排版**：它把结果排成"字符网格"（含 box-drawing、上/下标），
  这正是屏幕渲染要的东西，一行不动。
- **积分表、`eval_*` 全家桶**：CAS 的价值所在。只有 `eval_draw`/`eval_exit` 换成空实现。
- **符号表、求值器、GC**：算法未动，只换尺寸来源和错误出口。

## 4. 实测数据（PC，gcc -O2，全部为实测值）

### 4.1 `sizeof(struct atom)`

| 平台 | 大小 | 组成 |
|---|---|---|
| x86-64 | 24 B | 8 B union + 对齐 |
| **xtensa-esp32s3** | **16 B** | union 8 B（指针 4 B）+ 3 × uint8 + 对齐到 8 |

> 用 `xtensa-esp32s3-elf-gcc -S` 直接编译取 `sizeof`，不是估算。

### 4.2 池需求（按"峰值已提交块数"计）

| 负载 | 块数（8192 原子/块） | 原子数 | 字节（16 B/原子） |
|---|---|---|---|
| 常用计算（`host/bench/typical.txt` 18 条） | **11** | 90 k | 1.4 MB |
| `misctest`（上游自测） | 40 | 328 k | 5.2 MB |
| `selftest`（上游自测，含量子计算段） | **72** | 590 k | 9.4 MB |

### 4.3 GC 阈值

在 8192 原子/块、池 200 块的条件下，阈值 2 000 / 8 000 / 20 000 / 39 321
对 `selftest` 的**峰值块数完全一致（72）**——因为峰值是真实存活量，不是垃圾。
所以阈值只影响**速度**，不影响内存上界；默认取"池的 10%"（39321）。

### 4.4 上游测试套件的定位

`selftest` 峰值 590 k 原子 = 9.4 MB，**超过 8 MB PSRAM 的可用量**。
它是压力测试，不是设备负载：设备上跑到会得到一条
`Stop: out of memory` 并**优雅返回**（不是崩溃），这正是 §2 第 7、8 条改动的目的。
设备池按常用负载留 4 倍余量：**48 块 × 8192 = 393 k 原子 = 6.3 MB**。

## 5. 宿主机回归怎么跑

```bash
tools/build_host.sh                       # -> host/build/cas_regress.exe
./host/build/cas_regress.exe host/bench/typical.txt     # 设备同款池（48×8192）
CAS_POOL_BLOCKS=200 ./host/build/cas_regress.exe --quiet eigenmath-main/test/selftest
```

默认参数与 `firmware/main/app_main.c` **完全一致**，所以 PC 上能复现设备的内存边界；
跑上游套件时用环境变量放大池。`Stop:` 行数即失败数，退出码非 0。

## 6. 构建期踩过的坑

1. **`-include` 被 CMake 去重**：`target_compile_options` 里写两个 `-include` 会被合并成一个，
   第二个头文件被当成源文件 → `cannot specify '-o' with '-c' ... multiple files`。
   必须写成 `"SHELL:-include a.h -include b.h"`。
2. **`defs.h` 没有 include guard**，而它又被强制 `-include`：任何 .c 里再 `#include "defs.h"`
   都会 `redefinition of struct atom`。
3. **`-Werror` + 上游代码**：`eval_multiply.c` 有 `-Wmaybe-uninitialized`。
   上游 Makefile 从来不开 `-Wall`，所以 cas_core 组件单独加 `-w`，不去改上游代码。
4. **`LINE_MAX` 与 libc 冲突**：`console.c` 里改名 `CONSOLE_LINE_MAX`。
5. **IDF v6 的 UART 头文件搬家**：`driver/uart.h` → 需要 `REQUIRES esp_driver_uart`。
6. **Windows 上的 gcc 不认 `/c/...` 路径**（`-I`/`-include`）：用 `cygpath -m` 转。
