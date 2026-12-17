# AGENTS.md — 工作履历与工程笔记

本文件记录在这个 Eigenmath 工程上做过的工作、发现的问题、以及踩过的坑。
目的是让后续接手的人（或 Agent）不必重复调查。

工程根目录：`C:\Users\Administrator\Documents\C_Code\eigenmath-main`

---

## 1. 工程概况

Eigenmath 是一个符号/数值/可视化数学引擎，有 **C** 与 **JavaScript** 两套实现，
共用同一套 Eigenmath 语言。

| 位置 | 内容 |
|---|---|
| `src/*.c` + `src/defs.h` + `src/prototypes.h` | C 引擎源码（单文件拼合成 `eigenmath.c`） |
| `eigenmath.c` / `eigenmath.exe` | C 引擎的单文件产物与可执行文件 |
| `js/src/*.js` | JS 引擎源码（拼合成 `js/eigenmath.js`） |
| `js/eigenmath.js` | 浏览器版引擎（读 `#stdin`，写 `#stdout`，公式与图像渲染为 SVG） |
| `js/index.html` | 浏览器界面（本次新增） |
| `doc/*.tex` | 英文 LaTeX 文档（`index.tex` 是 1515 行的函数索引） |
| `教程文档.md` | 中文教程（本次新增，24 章 + 4 附录） |
| `test/selftest` 等 | 官方自检脚本（用 `check()` 断言） |

### 构建方式

```powershell
# C 引擎（PowerShell，注意顺序）
$parts = @()
$parts += [System.IO.File]::ReadAllText((Resolve-Path src\LICENSE))
$parts += [System.IO.File]::ReadAllText((Resolve-Path src\defs.h))
$parts += [System.IO.File]::ReadAllText((Resolve-Path src\prototypes.h))
Get-ChildItem src\*.c | ForEach-Object { $parts += [System.IO.File]::ReadAllText($_.FullName) }
[System.IO.File]::WriteAllText((Join-Path (Get-Location) "eigenmath.c"), ($parts -join ""))
gcc -Wall -O0 -o eigenmath.exe eigenmath.c -lm

# JS 引擎
$parts = @()
$parts += [System.IO.File]::ReadAllText((Resolve-Path js\LICENSE))
Get-ChildItem js\src\*.js | Sort-Object Name | ForEach-Object { $parts += [System.IO.File]::ReadAllText($_.FullName) }
[System.IO.File]::WriteAllText((Join-Path (Get-Location) "js\eigenmath.js"), ($parts -join ""))
```

> **构建顺序有坑**：`src/prototypes.h` 是由 `src/*.c` 生成的（`tools/make-prototypes.c`），
> 新增 C 函数后必须把原型加进 `prototypes.h`，否则报 `implicit declaration`。
>
> JS 的拼接顺序按 `Get-ChildItem | Sort-Object Name`（区域感知排序），
> 它把 `bignum.js` 排在 `bignum_add.js` **之后**。这与 `cat src/*.js` 的 C locale 顺序
> **不同**。上游 `eigenmath.js` 用的是后者（`const BIGM` 在 8383、`bignum_add` 在 1573）。
> 目前仓库里的 `js/eigenmath.js` 用的是区域感知顺序，能正常工作
> （整个 bundle 在 `run()` 之前就求值完毕，`const` 已初始化），
> 但换机器重建会得到**字节不同**的文件。这一点已写进 `js/Makefile` 注释。

---

## 2. 本次完成的工作

### 2.1 中文教程 `教程文档.md`

由 `doc/*.tex` 整理改写，约 73 KB，24 章 + 4 附录，约 1 万中文字，152 个示例块。

- 说明文字中文；代码、函数名、结果保持原样；数学式用 LaTeX。
- 覆盖：语法、符号、单位、函数定义、算术、复数、张量、线代、回归、绘图、
  导数、模板函数、拉普拉斯、积分、弧长、线积分、曲面面积、曲面积分、
  量子计算、统计特殊函数、17 条技巧、73 项函数参考手册。
- 附录：浏览器版说明、中英术语表、常见报错排错、核对说明。

**核对方法**：把文档里所有可执行示例块提取出来，同时喂给 C 引擎和 JS 引擎跑一遍。
最终 **152/152 全部通过**（唯一排除的是 `./eigenmath demo/...` 这类终端命令）。

### 2.2 浏览器界面 `js/index.html`

零依赖单文件界面，`file://` 双击即用，不需要 Web 服务器。

- 带行号编辑器、`Ctrl/⌘+Enter` 运行、12 个内置示例
- 浅色/深色/跟随系统三态主题（记忆到 `localStorage`）
- 可拖拽分栏，窄屏自动堆叠
- 状态栏耗时统计、错误红色高亮
- URL 参数：`?theme=dark&example=5&autorun=1`、`?script=...`

保留了引擎固定的 `#stdin` / `#stdout` / `run()` 接口，
所以 `test/selftest.html` 与 README 里的既有嵌入方式不受影响。

### 2.3 引擎深色主题适配

**问题**：`draw_formula.js`、`draw_line.js`、`emit_points.js`、`printbuf.js`
把 SVG 颜色**硬编码成 `black`**，深色主题下公式和函数图像完全看不见。

**修复**：改用 `currentColor`，让输出跟随容器文字颜色。
`printbuf.js` 另加了 `eigenmath-output` / `eigenmath-info` / `eigenmath-error` 类名便于主题化。

**顺带优化**：函数图像原先每个采样点输出一个 `<circle>`（300 点 = 300 个 DOM 节点），
改为单个 `<path>`（`stroke-width:4` + 圆头端点，视觉等价），DOM 节点降到 1。

### 2.4 修复函数曲线绘制错误（重要）

**症状**：`draw()` 画出的曲线有多余的横穿直线，双曲线两支之间被斜线连起来。

**根因**：在 `eval_draw.js`。`draw_pass1` 按顺序采样 301 个点填满 `draw_buf`，
`draw_pass2` 再把加密采样点**追加到数组末尾**——它从不插入到对应位置。
所以缓冲区顺序是"第一遍全部点 + 第二遍全部点"，参数顺序错乱。

这在原版**不会暴露**：上游 `emit_points` 是每个点画一个独立 `<circle>`，点之间没有连线。
是 2.3 里"改成单个连通 `<path>`"这一步把这个潜伏的顺序问题引爆了。

**修复**：在 `eval_draw.js` 两次 pass 之后、`emit_graph()` 之前，新增
`sort_draw_buf()` 按参数 `t` 稳定排序并去重。参数 `t` 沿曲线单调递增
（显式绘图的 `t` 就是自变量，参数方程同理），所以排序即路径顺序。

**验证**：`orderInversions` 从 1 降到 0；`1/x` 正确断成 2 段（`M=2`）；
圆闭合；利萨茹、`tan(x)`、`sin(x)` 全部正常。

### 2.5 修复 `abs` 作用在向量上不化简（重要）

**症状**：`abs((1,2t))` 得到 $\left[4\operatorname{abs}(t)^2+1\right]^{1/2}$，
而不是 $\sqrt{1+4t^2}$。被积函数里带着 `abs(t)`，积分表命中不了，
于是文档里 5 个依赖 `abs` 化简向量模的示例全部报 `unsolved integral`。

**根因**：`absfunc` 的向量分支用 `abs(v_i)^2` 累加，而 **`abs(x)^2` 不化简**。
引擎知道"实符号的 $\overline{x}x\to x^2$"，但不知道 `abs(x)^2 → x^2`。

**修复**（`js/src/eval_abs.js` 与 `src/eval_abs.c` 同步）：
向量分支从 `abs(v_i)^2` 改为 `conj(v_i)·v_i`。两者数学上完全等价
（$\overline{z}z=|z|^2$），但这个形式正好落在引擎已有的化简能力上：
实符号走 $\overline{x}x\to x^2$，复数走 $\overline{z}z$ 直接算成数值。

这不是新发明的写法——标量分支里 `abs(1+2i) → sqrt(5)` 用的就是同一套
`conjfunc()` + `multiply()`。

**效果**：文档 5 个示例（弧长例 1、例 2，线积分例 1，曲面面积例 1、例 3）
**全部恢复原始写法并求出原文结果**。标量行为零变化。

**同步改了 C 引擎**，`eigenmath.exe` 已重新编译。

**顺带修正的测试**：`test/selftest` 原第 351 行
`check(abs((x,y)) == sqrt(abs(x)^2+abs(y)^2))` 把旧的未化简形式写死了，
必然失败。改为断言正确行为 `check(abs((x,y)) == sqrt(x^2+y^2))`。
注意旧形式**无法**证明与 `sqrt(x^2+y^2)` 相等（因为 `abs(x)^2` 不化简），
所以没有保留"两者相等"的断言——那正是这个 bug 的另一面。

### 2.6 纠正自己的错误结论（重要）

整理教程时我曾断言第 19 章例 2（$z=x^2+2y$ 曲面面积）的闭式结果
$\tfrac{5}{8}\log 5+\tfrac{3}{2}$ "无法复现"，并把教程改成数值结果 1.86155。

**这个结论是错的**，错在我算错了叉积的模：

$$\frac{\partial S}{\partial x}\times\frac{\partial S}{\partial y}=(-2x,-2,1)
\quad\Rightarrow\quad
\left|\cdots\right|=\sqrt{4x^2+5}\ \text{（不含 } y\text{）}$$

不是 $\sqrt{1+4x^2+4y^2}$。引擎给出的 $\tfrac{5}{8}\log 5+\tfrac{3}{2}=2.5059$
与 $500\times500$ 黎曼和**完全一致**，文档原文是对的。

教程已改回正确值。**教训**：不要用自己的手算去否定引擎的结果，先独立数值验证。

### 2.7 让编译出的 .exe 能绘图：`tools/plot.js`

**背景**：C 版命令行**不能绘图**。`src/symbol.c` 里虽然注册了 `draw`，
但 `src/main.c` 的实现是空壳——只 `push_symbol(NIL)` 就返回：

```c
void
eval_draw(struct atom *p1)
{
	(void) p1; // silence compiler
	push_symbol(NIL);
}
```

所以在 .exe 里执行 `draw(x^2)` **零输出且退出码为 0**，不报错，
容易让人误以为是自己用法不对。`globals.c` 里的 `drawing` 变量也是废弃的
（只在 `run.c` 里被置 0，无人读取）。

C 版真正的"可视化"只有 `fmt.c` 的**二维文本公式排版**（分式、指数、根号）。

**做法**：新增 `tools/plot.js`，调用 `eigenmath.exe` 逐点求值并生成独立 SVG。

```powershell
node tools/plot.js "x^2"
node tools/plot.js "1/x" --min -5 --max 5 -o inv.svg
node tools/plot.js --x "cos(t)" --y "sin(3*t)" --min 0 --max 6.283185307
```

**关键技术点（都经过实测）**：

1. **`tty` 开关控制输出形式**。`eval_print.c` 的 `print_result` 里：

   ```c
   p1 = get_binding(symbol(TTY));
   if (p1 == symbol(TTY) || iseqzero(p1)) { display(); }   // 二维文本排版
   else print_infixform(p2);                               // 一行一个值
   ```

   注意逻辑是**反的**：`tty` 未绑定或 `tty=0` 都走 `display()`（二维排版），
   只有设成**非零**（如 `tty=1`）才走线性 `print_infixform`。
   要拿一行一个数值，必须 `tty=1`。

2. **错误是按文件隔离的**。引擎语言没有 try/catch，`run()` 的 `setjmp`
   在函数入口，所以一次 `Stop: divide by zero` 会终止整个脚本
   （实测：`1/0` 之后的语句全都不执行）。但 `main()` 是
   `for (i = 1; i < argc; i++) run_infile(argv[i]);`，**每个 argv 文件各自
   `run()` 一次、各自 setjmp**，所以一个文件出错不影响其他文件。
   实测三文件（中间那个除零）：前后两个照常输出。
   脚本据此**为每个采样点写一个临时文件**，整批一次性传给同一进程。
   效果：`1/x` 用 201 个采样点（正好命中 x=0）只丢掉 1 个点。
   单次调用约 5.8 ms，200~600 点完全可接受。

3. **引擎不用科学计数法**。`infixform` 把极小/极大的双精度数打印成两个记号：

   ```text
   -1.79588 10^(-10)
   ```

   必须专门识别，否则靠近零点的样本会被误判为"无法解析"而丢弃
   （表现为参数曲线上出现莫名断口）。顺带发现这种形式**也是合法输入**，
   引擎会把它显示成 $-1.79588\times10^{-10}$。

4. **参数方程不能拿参数当横坐标**。第一版把 `mapX(t)` 当成横坐标，
   于是 (cos t, sin 3t) 被画成横跨全宽的"正弦波"。
   正确做法是用 `p[0]`、`p[1]` 两个分量。此 bug 是视觉复核发现的。

5. **参数方程需要等比例坐标**。否则圆会被画成椭圆（因为绘图区非正方）。
   现在参数模式下自动取两轴同一比例（除非用户显式指定窗口）。

**验证**：13/13 用例通过（`x^2`、`1/x`(201点)、`1/x^2`、`sin`、`tan`、
`sqrt`、`log`、`10^x`、`exp(-x^2)`、圆、利萨茹、阿基米德螺线、强制窗口）。
结构性核对：圆 346×346（正圆）、利萨茹闭合（首尾间隙 0.0、单一子路径）、
`1/x` 正确断成 2 段（`M=2`）。

**视觉复核的教训**：agnes 视觉模型报告 `1/x` 在 x≈0 处有"垂直横穿直线"，
但路径级核对显示 `segments crossing x=0 : 0`、`M=2`——它把**灰色 y 轴**
当成了连线。同一次复核中它正确发现了参数方程的坐标映射 bug。
**结论：模型的"缺陷"报告必须用结构/数值证据复核，既不能全信也不能全弃。**
（为此把坐标轴改成更细更浅的灰色 `#9ca3af`/1px，与曲线 `#2563eb`/2px 区分开。）

---

## 3. 积分表能力边界（未完成）

### 3.1 现象

```
defint(sqrt(1+4x^2+4y^2),x,0,1,y,0,1)
Stop: defint: unsolved integral
```

两个积分顺序都失败。

### 3.2 根因

第一步对 $x$ 积分是**能成功的**，结果里会出现：

$$\log\!\left(4y+2\sqrt{4y^2+1}\right)$$

而积分表里没有 $\int\log(ax+b\sqrt{cx^2+d})\,dx$ 这一形式，所以第二步卡住。

积分表的查找机制（`eval_integral.c`）：
- `decomp()` 从被积函数里提取候选值，压栈
- `integral_search_nib()` 用候选值给模式变量 `$a` `$b` 赋值，逐个试
- 模式的 `x` 映射到 `$x`（即 `SX`），`a`→`SA`，`b`→`SB`（见 `scan.c` 的 `scan_symbol`）
- **只有 `a`、`b`、`x` 三个模式变量**

### 3.3 尝试过但**失败**的方案（不要重复）

我尝试加一条规则：

```
"log(a x + b sqrt(c x^2 + d))",
"x log(a x + b sqrt(c x^2 + d)) - (b c) sqrt(c x^2 + d) / c",
```

**这条答案是错的**。我推导时把 $\dfrac{A'}{A}$ 误当成 $\dfrac{bc}{\sqrt{cx^2+d}}$，
实际是 $\dfrac{a\sqrt{cx^2+d}+bcx}{ax\sqrt{cx^2+d}+bcx^2+bd}$。
用 sympy/mpmath 高精度数值积分验证，残差达 $O(1)$。

相关代码**已全部回退**（表项、`integral_log_radical_coeffs`、
`integral_coeff_of_term`、`log_radical_busy` 全局、四重循环搜索）。
`test/selftest` 里留了一条断言钉住当前（不求值）行为，防止将来被误改：

```
check(infixform(integral(log(a x + b sqrt(c x^2 + d)),x)) ==
      "integral(log(a x + b (c x^2 + d)^(1/2)),x)")
```

### 3.4 仍然保留的基础设施

为了让将来的实现能用上 `c`、`d` 两个模式变量，已经加好并且**无害**：

- `src/defs.h`：`SC` = `26*BUCKETSIZE+18`、`SD` = `26*BUCKETSIZE+19`
  （18/19 是关键字桶里 ARG9=17 之后的空位，已确认未被占用）
- `src/symbol.c`：`{ "$c", SC, NULL }`、`{ "$d", SD, NULL }`
- `src/scan.c`：`scan_symbol` 的 `scan_mode` 分支里加 `'c' → SC`、`'d' → SD`

这些只是让积分表模式里可以写 `c`、`d`，不影响任何现有行为。

### 3.5 如果要做，正确的做法

1. 用 sympy 求出 $\int\log(ax+b\sqrt{cx^2+d})\,dx$ 的**正确**闭式解
   （注意：这个积分比它看起来难，不是简单的 $x\log A - b\sqrt{cx^2+d}$）。
2. 用 mpmath 高精度数值积分在**多组**参数下验证残差 $<10^{-12}$。
3. 若答案含 $b\cdot c$ 之类的乘积，需要在 `integral_solve_nib` 里
   额外压入这些乘积作为候选（`decomp` 只产出被积函数里字面出现的子表达式）。
4. 表项答案里若再次出现同形状的 $\log$，`evalf()` 会重入同一规则导致无限递归，
   需要重入保护。
5. 如果闭式解过于复杂，**更稳妥的做法是不加**，让 `defint` 报错，
   由用户改用黎曼和（`sum`）或数值方法。

---

## 4. 踩过的坑（工具与环境）

### 4.1 PowerShell 跑 C 引擎的 selftest 会假报失败

```powershell
# 不可靠：会假报 Stop: check
$out = & .\eigenmath.exe test\selftest 2>&1
```

改用 Node 的 `execFileSync` 就正常（两个引擎都 PASS）。
**结论**：判断 C 引擎测试结果，用 Node/Python 的子进程调用，别用 PowerShell 重定向。

### 4.2 PowerShell 逐行跑 `check()` 是无效的

自检脚本里每条 `check()` 都依赖前面的符号定义与状态。
把单行抽出来单独跑，几乎必然失败。要么整文件跑，要么二分查找前缀。

### 4.3 Edge headless 截图

- **必须用 `--headless`（旧模式）**，`--headless=new` 会忽略 `--window-size`
  并固定输出 750×485。
- 参数要用 `Start-Process -ArgumentList @(...)` 数组形式传，
  用 `& $edge --window-size=$w,$h` 这种拼接会被弄坏。
- 加 `--force-device-scale-factor=1` 保证像素尺寸符合预期。
- 每次给独立的 `--user-data-dir`，否则会复用残留进程导致截图是旧的。
- 截图后用 `[System.Drawing.Image]::FromFile()` 核对**像素尺寸**，
  别只看文件大小。

### 4.4 `misctest` 的差异多半是随机数

`misctest` 里 `A[i] = floor(10 rand())`，每次运行结果不同。
该测试自己只断言 `sum(A) == sum(B)`。看到 `misctest` 输出差异先排除随机性。

### 4.5 `demotest` 在 Node 里会超时

它是很长的演示脚本，不是失败信号。

### 4.6 视觉复核要交叉验证

agnes 视觉模型曾把 `1/x` 的两支说成"画到了错误象限"（实际是对的）。
**模型描述会出错，数值/结构证据（path 命令数、坐标、残差）才是准的。**

### 4.7 不要用 `Remove-Item` + `Rename-Item` 改文件名大小写

Windows 文件系统大小写不敏感，`Rename-Item "Agents.md" "AGENTS.md"` 会因
"目标已存在"而失败；如果先 `Remove-Item "AGENTS.md"` 再改名，
可能把源文件也一起弄丢（本次就丢过一次）。
**改大小写请用 `Move-Item` 到临时名再改回，或直接重新写文件。**

---

## 5. 当前验证状态

| 项目 | 状态 |
|---|---|
| C 引擎 `test/selftest` | PASS |
| C 引擎 `test/misctest` | PASS |
| C 引擎 `test/chartest` | PASS |
| JS 引擎 `test/selftest` / `misctest` / `chartest` | PASS |
| `教程文档.md` 示例（C 与 JS 双跑） | 152/152 PASS |
| `js/index.html` 12 个内置示例 | 全部 PASS |
| `js/eigenmath.js` 与 `js/src/*.js` 拼接一致性 | 一致 |
| `eigenmath.c` 与 `src/*` 拼接一致性 | 一致 |
| `tools/plot.js` 绘图用例 | 13/13 PASS |
| 浏览器界面（浅/深、380–1440px） | 视觉复核无缺陷 |

---

## 6. 已知问题与待办

1. **积分表缺 $\int\log(ax+b\sqrt{cx^2+d})\,dx$**（见第 3 节），
   导致 `defint(sqrt(1+4x^2+4y^2),x,0,1,y,0,1)` 失败。
2. `js/eigenmath.js` 的拼接顺序依赖 PowerShell 的区域感知排序，
   与 `cat` 的 C locale 顺序不同（见 1 节）。已注释在 `js/Makefile`。
3. `js/index.html` 里示例 9 用了 `for(k,0,n-1, ...)`，
   C 与 JS 引擎都能处理，但要注意 `n-1` 是表达式而非字面量。
4. `draw()` 只在 JS 版有实现；C 版命令行**没有** `draw`
   （`src/main.c` 的 `eval_draw` 是空壳，文档里的 `draw` 是 macOS GUI 应用的功能）。
   命令行要绘图请用 `tools/plot.js`（见 2.7 节），或改用浏览器版 `js/index.html`。
