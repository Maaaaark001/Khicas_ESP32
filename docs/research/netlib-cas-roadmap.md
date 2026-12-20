# Netlib 后续可移植库与高级 CAS 功能缺口调研

> **2026-12-20 _p50 状态说明**：本文是 2026-12-19 的调研快照，其中多数“下一批”候选已在 _p41–_p48 落地（_p48 补单页启动器、主题并入 Settings、2D 多曲线/轴标签刻度/游标 HUD、采样表 tableplot、热图 heatmap、Graphest 多关系分色、3D 轴标签避让；_p49 Graphest 底栏/轴名布局；_p50 2D 缩放平移重采样、Graphest 五键菜单/公式光标/数值窗口/精度 1–4 px）（Cephes Airy/Bessel/misc/ellf、复数 polylog、Li/spline/lsq、随机数、复数高精度、3D 高度场/参数/隐式/等高线/填色等高线与 PNG 导出、Graphest 隐式/不等式绘图、Data CSV、实数非整数阶 Bessel、JacobiP/Gegenbauer、logistic/lognormal、高精度 erf/erfc）。最新能力矩阵、主流 CAS 对比与后续路线见 [`cas-comparison-2026-12-20.md`](cas-comparison-2026-12-20.md)；开工前请以该报告与 `AGENTS.md` 当前状态为准。

日期：2026-12-19。范围：仅调研，未实现新功能；OTA 5 MiB 调整见 `docs/research/giac-port-audit.md` §9.17。

> 进展（2026-12-19，_p44）：P0（Li、spline）与 P1（Cephes lmdif→lsq、cpolylog→复数 polylog）均已实现并真机验证，详见 `docs/research/giac-port-audit.md` §9.18。下文保留调研时基线与优先级作为历史记录。
>
> 进展（2026-12-19，_p45）：随机源统一 TinyMT32 并新增状态接口/无偏抽样，`khighprec.cc` 支持复数高精度，`lsq`/`spline` 可用性增强，并新增自定义 3D 高度场 `plot3d`；真机验证 247/247。详见 `docs/research/giac-port-audit.md` §9.19。
>
> 进展（2026-12-20，_p46）：3D 参数曲面/隐式等值面/等高线、PNG 导出；详见 §9.20。
>
> 进展（2026-12-20，_p47）：2D 参数/极坐标/ODE 方向场与解曲线、Graphest 隐式/不等式绘图、3D 填色等高线/色标/刻度、Data 表格 CSV、JacobiP/Gegenbauer、logistic/lognormal、实数非整数阶 Bessel、高精度 erf/erfc；详见 §9.21。_p48 进展：单页 3×3 启动器（首行 Calculator/Graphest/Data，主题并入 Settings）、2D 多曲线 8 色与轴标签/刻度/游标读数、`sampletable`/`tableplot`、`heatmap` 8 色图与色标、Graphest 4 条关系分色/轴刻度、3D 轴标签避让；详见 §9.22。_p49 进展：Graphest 底栏避让与轴名贴零轴，详见 §9.23。_p50 进展：显式 2D plot 缩放/F5 平移后按新边界重采样，Graphest 252×156 逐像素 truth map、默认 1 px 可调 1–4 px、F1 公式光标/F2 窗口/F3 显示/F4 导出/F5 视图、示例与 QUIT；相关探针 5/5，详见 §9.24。

当前基线：KhiCAS@ESP32-S3（320×240、240 MHz、无 WiFi），giac-port 活动词法表 749 命令，`calc.bin` 0x3ab870（3,848,304 B）；OTA 双槽各 5 MiB，镜像余量 0x154790（26.6%，约 27%）；storage 5.875 MiB。

方法：CAS 对比部分由单个 `tokenrhythm/xing4.1-preview` 文本子代理完成，按 `/anysearch` skill 检索官方/社区资料（未使用图像）；本机同时下载并审计 Netlib 原始 `.tgz` 源码，用 `tools/giac-host/build/giac_host.exe` 做可复现探针，对子代理的结论逐条源码核证并修正。AnySearch 的 `extract` 对 Netlib 大索引页曾报错，Netlib 页面/源码改用官方 URL 的 `web_fetch` 与直接下载校验。

## 1. 结论摘要

- Netlib 剩余值得优先考虑的不是整套大库，而是 Cephes 里两个尚未移植、与现有命令不重复的 C 模块：
  1. `cephes/linalg.tgz` 的 `lmdif.c`（MINPACK 非线性最小二乘的 C 翻译）→ 可补 `lsq` / 任意非线性拟合；现有回归命令只覆盖固定模型，`fsolve` 解方程但不是超定最小二乘。
  2. `cephes/c9x-complex.tgz` 的 `cpolylog.c`（复数 polylog，整数阶）→ 补复数/解析延拓；当前 `polylog(2,0.5+0.5*i)` 仍是符号形式。
  3. 可选小件：`cephes/cprob.tgz` 的 `kolmogorov.c`（243 行，Kolmogorov–Smirnov 分布）；cprob 其余函数大多已有等价分布命令。
- 不推荐继续大面积引入 Netlib：`ode`/`cprob` 多数与现有 `odesolve`/分布族重复，`qfloat` 依赖老式 x86 汇编/不可移植，`polyn`/`remes` 用途窄，Fortran 大库（QUADPACK、ODEPACK、MINPACK 原版、AMOS、EISPACK、SLATEC 等）对 5 MiB 槽和 ESP32 工具链不划算。
- 高级 CAS 计算器方面，HP Prime 的 CAS 本身就是 Xcas/giac 内核，所以很多“缺功能”其实是 KhiCAS 裁剪构建里已有代码未启用/未注册；真正适合先做的是：
  1. **`Li` 对数积分**：giac 2.1.0 的实现就是 `_Li(args) = _Ei(ln(args))`（`giac-2.1.0/src/misc.cc:7719-7724`），而 `Ei` 已在 `kcephes_more.cc` 生效；只需注册 `Li`、处理 x≤1/奇异点并加测试，属于近乎零成本的首选。
  2. **`spline` 样条**：上游 giac 2.1.0 `misc.cc` 已有纯符号 `_spline`（GSL 只用于可选的 `fast_spline_interp`），而本移植活动词法表没有 `spline`，`interp` 只是线性插值；优先从上游 giac 补，而不是引 Fortran DIERCKX。
  3. **非线性最小二乘 `lsq`**（Cephes `lmdif.c`）与**复数 `polylog`**（Cephes `cpolylog.c`）。
  4. 复数/非整数阶 Airy/Bessel 是真缺口（`evalf(Airy_Ai(i))` 仍符号、`BesselJ(1+i,2)` 报 Bad Argument Value），但需要 AMOS（Fortran）或自写，成本中高，放下一梯队。
- 已核证不是缺口的项目（不要重复投入）：`odesolve`、`desolve`、`eigenvals`/`eigenvectors`、`fsolve`、`fMin`、`gaussquad`、`interp`、`hermite`/`legendre`/`laguerre`/`tchebyshev1`/`tchebyshev2`、各概率分布，以及 `evalf(Gamma(1+2*i))`、`evalf(LambertW(i))`。

## 2. Netlib 候选库逐项评估

### 2.1 Cephes（已有 30+ 个 C 文件在树内，继续裁剪最省事）

| 包/文件 | 语言/规模（解压后） | 能补什么 | 与 KhiCAS 现状的关系 | 判断 |
|---|---|---|---|---|
| `linalg.tgz` → `lmdif.c` | C；1,792 行（含 demo `main`/`fcn`） | MINPACK Levenberg–Marquardt 非线性最小二乘 | `lsq` 不在活动词法表；现有 `linear_regression`/`exponential_regression` 等仅固定模型，`fsolve` 不是超定拟合 | **高价值/中成本，首选** |
| `linalg.tgz` → `eigens.c` | C；178 行 | 实对称矩阵特征值/向量（Jacobi，精度约 1e-10） | `eigenvals`/`eigenvectors` 已在活动词法表并在主机通过 | 低价值，不单独移植 |
| `linalg.tgz` → `simq.c` | C；177 行 | 高斯消元解线性方程 | `linsolve`/矩阵运算已有 | 低价值，跳过 |
| `c9x-complex.tgz` → `cpolylog.c` | C；279 行（另需复数 `clog`） | 复数 polylog（整数阶 n） | 当前 `polylog(n,x)` 仅实数 double；复数输入符号回退 | **高价值/低中成本，推荐** |
| `c9x-complex.tgz` → `cgamma.c` | C；329 行 | 复数 Gamma / log Gamma | `evalf(Gamma(1+2*i))` 已得 0.151904+0.0198049*i | 已有等价能力，跳过 |
| `c9x-complex.tgz` → 其余复数初等函数 | C；约 70 KB 整包 | 复数 sin/cos/log/pow 等 | giac 复数运算已内置；`clog.c` 1005 行含 float/long double 变体，按需裁剪 | 除 cpolylog 依赖外不引入整包 |
| `cprob.tgz` → `kolmogorov.c` | C；243 行 | Kolmogorov–Smirnov 分布（`kolmogorov`/`smirnov`） | `kolmogorov` 不在活动词法表，主机 `kolmogorov(1.0)` 保持符号 | 低优先，可顺手加 |
| `cprob.tgz` → 其余文件 | C；整包约 34 KB | 正态/学生/卡方/F/二项/负二项/Poisson/不完全 beta/gamma 等 | 已有 binomial、negbinomial、poisson、normal、student、chisquare、fisher、gammad、betad 等 pdf/cdf/icdf 及 rand* | 大量重复，不移植整包 |
| `ode.tgz` | C；`rungek.c` 365 行 + `adams3.c` 396 行 + `ssystem.c` | 自适应 Runge–Kutta / Adams 积分 | `odesolve` 已在活动词法表；主机 `odesolve(0..1,(t,y)->t+y,1)`→`[3.43657]`，`desolve` 亦可 | 已有能力，跳过 |
| `qfloat.tgz` | C/汇编；约 340 KB | 144/336-bit 扩展精度函数 | 依赖老式 x86 汇编（`qhead12.asm` 等）；已有 tommath 软件高精度框架 | 不可移植/不优先 |
| `polyn.tgz` | C；约 9 KB | 有理数/多项式算术 | 与 giac 多项式引擎重叠 | 跳过 |
| `remes.tgz` | C；约 11 KB | Remez 极小极大逼近（用于造库/系数） | 非用户 CAS 命令 | 跳过 |
| `cmath.tgz`、`bessel.tgz`、`ellf.tgz`、`misc.tgz`、`eval.tgz`、`ieee.tgz`、`ldouble.tgz`、`128bit.tgz`、`single.tgz` | C | 基础数学/已引入的 Bessel、椭圆、misc | `bessel`/`ellf`/`misc` 已裁剪移植；其余重复或精度/平台不适用 | 不再重复引入 |

#### `lmdif.c` 落地要点
- 来源：MINPACK 的公共领域 Fortran 版本，Steve Moshier 的 C 翻译；Cephes readme 声明归档内代码可自由使用、无担保（<https://netlib.org/cephes/readme>）。
- 文件含示例 `main()`、`fcn()`、固定数组 demo，移植时要剥离演示部分，只保留 `lmdif()` 及其辅助例程（`enorm` 等）；用 C++ 回调把 giac 表达式/变量表转成 `fvec`。
- 需要新命令层（例如 `lsq(exprs, vars, init)` 或 `lsq(data, model, params, init)`），处理 m≥n、初值、有限差分 Jacobian、收敛信息和失败码；这是中等工作量，但源码体积远小于 Fortran 原版或 LAPACK。
- 现有 `linear_regression`/`exponential_regression`/`logarithmic_regression`/`power_regression`/`polynomial_regression` 已覆盖常见固定模型；`lmdif` 的增量价值是任意用户自定义非线性模型、超定数据拟合。

#### `cpolylog.c` 落地要点
- 源码 279 行，`cpolylog(n, x)` 处理整数阶 n 的复数 x；依赖复数 `clog`、`powi`、`fac`、`zetac`，其中后三者已在 `giac-port/cephes/`（`fac.c`、`zetac.c`、`powi` 本地 helper）。
- 它是旧式 C99 complex 写法；建议在 C++ 包装中改成 giac/`std::complex<double>` 或裁剪 Cephes `clog.c` 的 double 分支，不要直接引整套 70 KB 复杂库。
- 当前实测：`evalf(polylog(2,0.5+0.5*i))`→`polylog(2.0,0.5+0.5*i)`（符号）；实数 `polylog` 已工作。移植后用 mpmath/SciPy 网格验证分支割线（x>1 的虚部/边界）和 n=-1、0、1、2、3 等。

#### `kolmogorov.c` 可选小件
- 243 行，提供 `kolmogorov(x)` 与 `smirnov(n,x)` 的 KS 分布；当前无此命令。仅当统计/假设检验教学是明确需求时顺手加；整包 cprob 不必引入。

### 2.2 Netlib 其他库（Cephes 之外）

| 库 | 语言/形态 | 评估 | 判断 |
|---|---|---|---|
| DIERCKX / FITPACK <https://netlib.org/dierckx/> | Fortran 77，光滑样条/曲面、自动节点选择 | KhiCAS 没有样条（`spline` 缺失，`interp` 仅线性）；但 Fortran + 大量依赖，翻译成本高。上游 giac 2.1.0 已有纯符号 `_spline`，应优先走那条路；C 版小三次样条也可自写 | 暂缓/不直接引入 |
| QUADPACK <https://netlib.org/quadpack/> | Fortran 77，自适应积分 | `integrate`/`gaussquad`/现有定积分引擎可用；Fortran 翻译和依赖成本高于增量价值 | 不优先 |
| MINPACK 原版 <https://netlib.org/minpack/> | Fortran 77，非线性方程/最小二乘 | 需要 `lmdif` 时优先用 Cephes 的 `lmdif.c`；`hybrd` 解方程与现有 `fsolve` 重叠 | 用 Cephes 替代 |
| ODEPACK / Netlib ODE <https://netlib.org/odepack/>、<https://netlib.org/ode/> | Fortran 77（LSODE、VODE、DASSL、DASKR 等） | 大规模刚性/DAE 求解器，`odesolve` 已能解常规 ODE；体积/移植量高 | 不优先 |
| AMOS <https://netlib.org/amos/> | Fortran 77，复数 Airy/Bessel | 可补当前复数/非整数阶 Airy/Bessel 真缺口，但需 f2c/翻译、约十个源文件；仅在复数特殊函数成为明确需求时考虑 | 第二梯队 |
| SPECFUN、FN <https://netlib.org/specfun/>、<https://netlib.org/fn/> | Fortran 77 | Airy/Bessel/erf/gamma 等大多已被 Cephes 实数版覆盖 | 重复，跳过 |
| EISPACK / LAPACK / ARPACK <https://netlib.org/eispack/> 等 | Fortran 77/大库 | 稠密特征值/分解已有 `eigenvals/eigenvectors`/`svd/qr/cholesky`；大型稀疏特征值非计算器核心 | 不优先 |
| FFTPACK | Fortran | `fft`/`ifft` 已在活动词法表 | 重复，跳过 |
| SLATEC <https://netlib.org/slatec/> | 超大 Fortran 集合 | 与 Cephes 重叠多，编译/维护不可控 | 不引入 |
| MESCHACH <https://netlib.org/c/>（Netlib C 库） | C；稠密/稀疏线性代数、特征值、SVD、迭代法 | 功能与 giac 已有稠密线性代数重叠；整库大、内存/代码尺寸不适合 5 MiB 槽；只值得在未来需要稀疏求解时抽单算法 | 不优先 |
| Brent `brent.shar`（Netlib/c） | C；一维极小化/求根 | `fMin`、`fsolve` 已有；无新增价值 | 跳过 |
| ACM TOMS/CALGO <https://netlib.org/toms/> | 大量分散 Fortran/C 算法 | 受 ACM Software Copyright and License Agreement 约束，质量/依赖参差；按单算法评估成本高 | 不作为下一批 |

## 3. 高级 CAS 计算器功能缺口（已交叉核证）

### 3.1 对比背景

- **HP Prime** 的 CAS 基于 Xcas/giac，因此其大量命令（`odesolve`、`desolve`、`laplace`、`ztrans`、`fourier_*`、分布族等）在上游 giac 里就存在；KhiCAS 的差距主要是构建裁剪/词法表注册/验证，而不是从零造算法。
- **TI-Nspire CX II CAS**：数值微分方程、交互式几何、统计/回归、CAS 编程（TI-Basic/Lua）；硬件/屏幕/系统生态差异大，不适合作为逐项移植清单。
- **Casio ClassPad fx-CP400**：CAS、Fourier/Laplace、统计、几何、电子表格；UI 依赖大屏触控，计算命令与 giac 高度重合。
- **HP 49G+/50g**：RPL 编程、单位/常数、财务 TVM；RPL 运行时不值得移植，单位/财务可以按命令级小件考虑。

### 3.2 现状矩阵（只列与下一批决策相关的项）

| 功能族 | 高级 CAS 中的代表 | KhiCAS 现状（源码/探针） | 价值/成本 |
|---|---|---|---|
| 对数积分 `Li(x)` | HP Prime/Xcas、Maxima `li(x)` 等 | **缺**；上游 giac 2.1.0 `_Li(args)=_Ei(ln(args))`（`misc.cc:7719-7724`）；`Ei` 已有，`evalf(Ei(ln(2)))`→1.04516（与 SciPy/mpmath `li(2)` 一致） | **高/极低，首选** |
| 样条 `spline` | HP Prime、TI-Nspire、Maxima | **缺**；`interp` 仅线性；上游 giac 2.1.0 `misc.cc` 有纯符号 `_spline`（约 6038–6142 行），GSL 仅用于可选快速路径 | **高/中低，推荐** |
| 非线性最小二乘/自定义拟合 | HP Prime、TI-Nspire、Maxima `lsquares` | `lsq` 缺失；仅固定模型回归命令；`fsolve` 不是超定拟合 | **高/中，推荐 Cephes lmdif** |
| 复数 polylog | Maxima、giac 上游 | `polylog` 实数 double 已有；复数输入符号回退 | **中高/中低，推荐 Cephes cpolylog** |
| 复数/非整数阶 Airy/Bessel | HP Prime、Maxima | 实数 Airy_Ai/Bi 与整数阶 BesselJ/Y/I/K 已有；`evalf(Airy_Ai(i))` 符号，`BesselJ(1+i,2)` 报错 | 中高/中高（AMOS 或自写） |
| ODE：`desolve`/`odesolve`/`plotode` | HP Prime、TI-Nspire | 活动词法表已有；主机 `desolve(y'-y=0,y)`→`c_0*exp(x)`、`odesolve(0..1,(t,y)->t+y,1)`→`[3.43657]` | **已有，无需移植** |
| 特征值/特征向量/线性代数 | HP Prime、Maxima | `eigenvals([[2,1],[1,2]])`→`3, 1`；`eigenvects` 可用；`svd/qr/cholesky` 等已恢复 | 已有，无需移植 |
| 正交多项式 | Maxima orthopoly 全族、HP Prime | `hermite(3,x)`→`8*x^3-12*x`；`legendre(2,x)`、`laguerre`、`tchebyshev1/2` 已在词法表并可用；只缺 JacobiP/Gegenbauer 等扩展族 | 中低/低中 |
| 分布族 | HP Prime/TI-Nspire/Maxima | binomial/negbinomial/poisson/normal/student/chisquare/fisher/gammad/betad/geometric/exponential/uniform/weibull/cauchy 的 pdf/cdf/icdf 及 rand* 已有；缺 hypergeometric、Kolmogorov-Smirnov | 中低/低 |
| 隐函数绘图 `plotimplicit` | HP Prime、TI-Nspire、ClassPad | **缺实现**：`static_extern.h` 有声明、`static_lexer_full.h` 有词条但活动词法表无；`giac-port/kplot.cc:2153` 的 `#if 0` 只是 `_cercle` 内分支，不是完整算法；上游定义在 `giac-2.1.0/src/plot.cc:13724+`，移植需带相关绘图代码 | 中/中高，非“开个宏” |
| 单位换算/物理常数 | HP Prime（CONVERT/MKSA）、HP 50g | `kprog.cc` 有 MKSA/常数表编译，但主机 `convert(1_m,ft)` 返回 `Bad Argument Value`；入口/语法需另查，不能当零成本已可用 | 待验证/暂不计收益 |
| 高精度特殊函数 | HP Prime 任意精度、Maxima bfloat | 15–120 位软件定点仅覆盖初等函数、LambertW 等；Gamma/Airy/Bessel 高精度未接入 | 中/中，tommath 扩展 |
| 财务 TVM/摊销 | HP Prime/HP 50g | `annuity/npv/irr` 等不在活动词法表 | 低中/小命令可自写；UI 不值得 |
| 3D 绘图、触控/彩色 UI、完整 Python | HP Prime/TI-Nspire/ClassPad | 320×240 无触控、无 WiFi；现有 `@@` Python-compat 足够脚本示例 | 低/高，不推荐 |

### 3.3 对子代理初稿的修正（避免误导后续实现）

- 初稿称 `plotimplicit` 只需在 `kplot.cc:2153` 启用 `#if 0`：**不成立**。该块是 `_cercle` 的单参数分支，只调用不存在的 `_plotimplicit`；`giac-port` 没有 `_plotimplicit` 定义，`static_extern.h` 的声明不能提供实现。
- 初稿称正交多项式仅有 Chebyshev：**不成立**。`hermite`、`legendre`、`laguerre`、`tchebyshev1/2` 均已在活动词法表，主机探针给出正确结果；只缺 JacobiP/Gegenbauer 等。
- 初稿称 `odesolve` 待验证：**已在本机 giac_host 验证**，`desolve` 也正常；无需把 ODE 列为首要缺口。
- 初稿把 `c9x-complex` 当作复数/非整数 Bessel 的现成来源：**不成立**。该包有复数 Gamma/polylog/初等函数，没有复数 Bessel；复数 Airy/Bessel 仍需 AMOS（Fortran）或自写。
- 初稿称单位换算是零成本可启用：**尚未证明**。源码有单位表，但主机 `convert(1_m,ft)` 报 `Bad Argument Value`；后续应先查正确语法/编译开关，再决定是否投入。

### 3.4 建议的下一批优先级

1. **P0（小改动、直接补功能）**：`Li`（复用 `_Ei(ln(x))`，注册词法/声明、处理 x≤1 与奇点、增加主机/真机用例）；`spline`（从 giac 2.1.0 `misc.cc` 移植纯符号实现；确认与现有 `interp` 的参数差异）。
2. **P1（有独特价值，源码现成）**：Cephes `lmdif.c` → `lsq` 非线性最小二乘；Cephes `cpolylog.c` → 复数 `polylog`。两者都需先在主机做数值网格对照，再估二进制体积；当前 OTA 余量 1.39 MB，仍有余地但应逐个合入。
3. **P2（按需求）**：Cephes `kolmogorov.c`；复数/非整数阶 Airy/Bessel（AMOS 或自写，成本中高）；JacobiP/Gegenbauer 等正交多项式；高精度特殊函数扩展。
4. **不建议**：整包引入 Fortran QUADPACK/ODEPACK/MINPACK/AMOS/EISPACK/SLATEC；3D/触控/彩色 UI；MicroPython 运行时；完整财务 UI；qfloat/128bit 老式精度库。

## 4. 关键来源

### Netlib 官方（源码/文档直接核证）
- Cephes 索引与包说明：<https://netlib.org/cephes/>（`linalg.tgz`、`ode.tgz`、`cprob.tgz`、`c9x-complex.tgz`、`qfloat.tgz`、`polyn.tgz`、`remes.tgz`）
- Cephes 许可/免责声明：<https://netlib.org/cephes/readme>
- Cephes 双精度函数文档：<https://netlib.org/cephes/doubldoc.html>
- Netlib C 库索引（MESCHACH、brent.shar 等）：<https://netlib.org/c/>
- DIERCKX：<https://netlib.org/dierckx/>；QUADPACK：<https://netlib.org/quadpack/>；MINPACK：<https://netlib.org/minpack/>；ODEPACK：<https://netlib.org/odepack/>；Netlib ODE：<https://netlib.org/ode/>；AMOS：<https://netlib.org/amos/>；SPECFUN：<https://netlib.org/specfun/>；FN：<https://netlib.org/fn/>；EISPACK：<https://netlib.org/eispack/>；TOMS：<https://netlib.org/toms/>
- Netlib 软件库总索引：<https://netlib.org/liblist.html>

### CAS 资料（由文本子代理用 AnySearch 检索；关键结论已用本机源码/探针复核）
- Xcas/giac 官方文档：<https://www-fourier.univ-grenoble-alpes.fr/~parisse/giac/doc/en/cascmd_en/cascmd_en.html>
- Maxima 文档分类（特殊函数、orthopoly、数值 ODE 等）：<https://maxima.sourceforge.io/docs/manual/Documentation-Categories.html>
- Casio fx-CP400：<https://edu.casio.com/intl/calculators/casgraphing/fxcp400/>；ClassPad II：<https://www.casio-intl.com/asia/en/calc/products/ClassPadIIfx-CP400/>
- TI-Nspire 二阶微分方程求解器知识库：<https://education.ti.com/en/customer-support/knowledge-base/ti-nspire-family/product-usage/29650>
- HP Prime 用户指南：<https://ftp.hp.com/pub/calculators/Prime/Documentation/Calculator/EN/User_Guide_EN_2018_01_12_1.pdf>
- HP Prime 命令表（社区整理）：<https://wiki.tiplanet.org/HP_Prime/Commands>
- HP Prime CAS 数学资料：<https://literature.hpcalc.org/community/hpprime-calc-math-en.pdf>；HP 49/50 文档库：<https://www.hpcalc.org/hp49/docs/>

### 本仓库第一手证据
- 活动词法表 `giac-port/static_lexer.h`（749 条命令；`odesolve`/`desolve`/`eigenvals`/`hermite` 等存在；`Li`/`spline`/`lsq`/`kolmogorov`/`hypgeom`/`erfinv`/`plotimplicit` 不在其中）。
- `giac-2.1.0/src/misc.cc:7719-7724`：`gen _Li(const gen & args,GIAC_CONTEXT){ return _Ei(ln(args,contextptr),contextptr); }` 及 `at_Li` 注册。
- `giac-2.1.0/src/misc.cc:6030+`：上游 `_spline` 纯符号实现；`giac-2.1.0/src/maple.cc:1794+` 的 GSL 快速样条是另一条路径，不是 `_spline` 的必要依赖。
- `giac-2.1.0/src/plot.cc:13724+`：上游 `_plotimplicit` 定义；`giac-port/kplot.cc:2153` 的 `#if 0` 仅是 `_cercle` 分支。
- `giac-port/kcephes_more.cc`：`Ei`/`polylog`（实数）/椭圆函数/Jacobi 已生效；`tools/giac-host/build/giac_host.exe` 探针结果见 §3.2。
