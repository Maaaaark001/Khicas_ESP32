# KhiCAS@ESP32-S3 与主流高级 CAS 计算器对比（2026-12-20，_p47 更新）

> 本报告以当前工作树（_p47，固件 `calc.bin` 0x3d55c0 ≈4.02 MB，活动词法表 768 条命令，主机 255/255，真机本地回归 290）为依据，对比 TI-Nspire CX II CAS、Casio ClassPad II fx-CP400、HP Prime、HP 50g 等主流高级 CAS 计算器。主流机型只列公开产品页/官方指南能核证的能力族，不把不同固件版本的小差异当作结论；本机结论以仓库代码、主机探针和真机日志为准。

## 1. 结论摘要

- **计算内核继续加厚**：_p39–_p47 累计补上软件高精度（实数+复数 15–120 位）、四元数、igamma/svl、调和数/LambertW、Cephes Airy/Bessel/misc/ellf、Li/spline/非线性 lsq、TinyMT 随机源、3D 与 PNG 导出、Graphest 隐式/不等式绘图、Data 表格 CSV、JacobiP/Gegenbauer、logistic/lognormal、实数非整数阶 Bessel 及高精度 erf/erfc。
- **P0 高级绘图基本落地**：KhiCAS Graph2d 现可画 2D 参数/极坐标/ODE 方向场与解曲线并 `STO>` 导出 PNG；Studio 新增独立 **Graphest**（C++17 裁剪区间算术核心，未编译任何 Rust）负责隐式方程/不等式区域；3D 新增 `fill=1` 填色等高线、右侧色标和 x/y/z 轴刻度数值。
- **P2 一部分已落地**：Studio 新增 5×4 交互 Data 表格（编辑/实时统计/CSV 保存清空重载）；Examples 从 11 增至 15 个；新增 `logisticd*`/`lognormald*` 与 `JacobiP`/`Gegenbauer`。但脚本文件 I/O、交互几何画板、更多分布/多项式仍未成体系。
- **剩余差距集中在深度而非“有没有”**：复数阶 Airy/Bessel、高精度 Gamma/Zeta/Bessel 等特殊函数、3D 网格导出 OBJ/CSV、通用脚本文件读写、交互几何与更完整的统计/单位/财务工作流。硬件形态（320×240 无触控、无 WiFi、实体键盘未焊）也不能靠补命令消除。

## 2. 本机当前能力（_p47 基线）

| 功能族 | 现状 | 证据/备注 |
|---|---|---|
| 符号/数值 CAS | 768 条活动命令（510 kept + 258 added）；展开、因式、化简、极限、级数、求和、积分、方程求解、线性代数、统计、Laplace/Z 变换、ODE 求解命令 | `giac-port/static_lexer.h`；`tools/test_giac_host.py` 255/255；真机 _p47 回归 290 |
| 高精度 | 15–120 位软件定点 `evalf`（tommath，无 MPFR）：实数与复数四则、初等函数、幂、LambertW 主支；_p47 增加实数 `erf/erfc` 高精度（Taylor/Laplace 连分式） | `khighprec.cc`；仅精确整数/有理/`i` 保证满精度，`_DOUBLE_` 字面量仍 double；复数 erf/erfc、Gamma/Zeta/Bessel/Airy 高精度未接入 |
| 特殊函数 | 实数双精度 `Airy_Ai/Bi`；`BesselJ/Y/I/K` 支持整数阶与实数非整数阶（负阶/负参数奇偶关系、K 大阶递推、非整数 K 自适应 Simpson）；`Si/Ci/Ei/Shi/Chi/Dawson/FresnelS/C/expn/polylog`、`EllipticK/E/F`、`JacobiSN/CN/DN/AM`、`lgamma/ugamma/harmonic/LambertW`；复数 polylog（整阶） | Cephes 2.8 裁剪 + `kp47.cc`/`kmoyal.cc`；复数阶 Bessel、复数 Airy 仍缺；非整数 Bessel 为实数双精度 |
| 数值优化/插值 | 线性/约束 `lsq`；非线性 Levenberg–Marquardt（weights/fixed/tol/maxfev/info 诊断）；符号 `spline`（端点、外推） | 实数双精度；没有完整置信区间/残差图/稳健回归 |
| 随机数/概率 | 每 context TinyMT32，硬件熵播种、`srand(seed/state)`、`randseed/randstate`、`randperm`、无放回/有放回/加权 `sample`；Poisson/几何/卡方/t/F 等已有；_p47 新增 logistic、lognormal 密度/CDF/逆 CDF；JacobiP/Gegenbauer 正交多项式 | TinyMT32 非密码学安全；默认固定种子 1234567，首次随机或无参 `srand()` 用硬件熵；多项式 n=0..200 符号递推 |
| 2D 绘图 | KhiCAS：`plot`、`plotparam`、`plotpolar`、`plotfield`、`plotode`，`STO>` 导出 `/storage/plot2d.png`；Studio Graphest：隐式方程/不等式、逻辑组合、比较链、abs/floor/ceil/min/max 等 | Graphest 160×90 网格、double 区间算术、三值细分、1,600,000 预算；无 `plotimplicit`/`plotinequation` CAS 命令；Graphest 不支持参数/极坐标/3D/复数/任意精度证明 |
| 3D 绘图 | `plot3d` 高度场（默认 21×21，上限 121×81）；`plotparam3d`（默认 17×17，3..41）；`implicitplot3d`/方程重载（默认 11³，5..19，marching tetra）；`plotcontour3d` 等高线（默认 31×31、levels=10）并支持 `fill=1` 填色、色标 3 个 z 数值、x/y/z 轴刻度数字 | 自定义画家算法；方向键旋转、F1 Wire/Thick/filled bands、F2/F3 缩放、F4 轴、F5 重置、Exit 退出；`STO>` 导出 `/storage/plot3d.png`；无 OBJ/CSV、透明度、裁剪、动画、参数化体积 |
| 导出/文件 | 3D `/storage/plot3d.png`、2D `/storage/plot2d.png`、Graphest `/storage/graphest.png`（320×240 8-bit 调色板 PNG）；Data 表格 `/storage/table.csv`（5×4 数值往返）；Studio Files 可看 PNG 大小/元数据 | 仅 PNG 与固定表格 CSV；无通用 CSV 导入、OBJ/SVG/PDF、批量/时间戳导出 |
| 脚本/UI | Studio 3×3 两页启动器（第一页 9 项含 Graphest，第二页 Data）；15 个示例（新增 field/filled/random/hprec）；`.py` 用 giac `@@` Python-compat 逐行执行；KhiCAS 菜单/主题化底栏 | 非 MicroPython；无 import/模块/标准库；无脚本库管理/通用文件读写命令/交互几何画板；实体键盘矩阵待做 |

## 3. 对比矩阵（功能族视角）

| 能力族 | 主流高级 CAS 的代表能力 | KhiCAS@ESP32-S3 现状 | 差距/判断 |
|---|---|---|---|
| CAS 语言与符号核心 | TI-Nspire CX II CAS 的 CAS 与数学功能；ClassPad II 的 CAS/几何/统计；HP Prime 基于 Xcas/giac 的 CAS；HP 50g 的 RPL/CAS | giac 内核 + 768 活动命令，保留上游大量符号算法 | 基础核心接近便携 CAS；差距在交互、生态和边界覆盖 |
| 任意精度 | HP Prime CAS、Maxima/桌面 CAS 的任意精度数值 | 15–120 位定点软件实现；实数+复数初等函数/LambertW；实数 erf/erfc | 中高；继续扩展高精度特殊函数（Gamma/Zeta/Bessel/Airy、复数 erf）与更多分支 |
| 2D 高级绘图 | HP Prime Advanced Graphing/隐式关系；TI-Nspire/ClassPad 的参数、极坐标、几何作图；各机统计图 | KhiCAS 参数/极坐标/ODE 方向场/解曲线；Graphest 隐式方程/不等式区域（离线可靠细分） | 已从“缺”变为“有两套互补工具”；Graphest 尚不支持参数/极坐标/3D/复数，不是 GraFEP 级别任意精度证明；KhiCAS 无 `plotimplicit` 原生命令 |
| 3D 绘图 | HP Prime 等支持 3D 函数/参数图与旋转缩放；桌面 CAS 有隐式等值面、光照、色图、裁剪、动画 | 高度场/参数/隐式等值面/等高线（含填色）+ 色标/轴刻度 + 旋转/缩放/线框/轴/重置 + PNG | 已是可用的移动 3D；仍缺 OBJ/CSV 网格导出、透明度、裁剪、动画、参数化体积、光照参数 |
| 特殊函数/复数域 | Mathematica/Maxima/HP Prime 覆盖复数阶 Bessel、Airy、超几何、高精度特殊函数 | 实数 Airy、整数/实数非整数阶 Bessel、Cephes misc/ellf、复数 polylog（整阶）；实数高精度 erf/erfc | 中高价值/中高成本；复数阶 Airy/Bessel 与高精度 Gamma/Zeta/Bessel 未做；不整包引入 AMOS/Fortran 运行时 |
| 微分方程 | TI-Nspire 数值微分方程求解器；HP Prime/giac `desolve/odesolve`；主流机有斜率场/解曲线交互 | 上游 `desolve`/`odesolve`/`laplace`/`ztrans` 已有；`plotfield` 方向场 + `plotode` 解曲线已真机验证 | 仍缺同一界面里方向场+可调初值/参数滑块的交互式 ODE 浏览器；两者目前需分别调用 |
| 线性代数/统计/拟合 | 主流机矩阵、特征值、统计回归、分布函数；HP Prime/ClassPad 有电子表格/数据应用 | 线代/统计/分布/非线性 lsq/样条已有；Studio Data 5×4 表格 + CSV 往返；logistic/lognormal 与 JacobiP/Gegenbauer | 数值引擎较全；Data 是小型固定表格，不是完整电子表格；缺置信区间、残差图、通用 CSV/导入、更多分布/正交多项式 |
| 编程与脚本 | TI-Nspire TI-Basic/Lua/Python；HP Prime PPL/Python；HP 50g RPL；ClassPad Basic | `@@` Python-compat 逐行执行；15 个内置示例；无 MicroPython/import/模块/标准库 | 生态差距明显；优先脚本文件 I/O、错误诊断、脚本库/示例覆盖，不贸然塞入 MicroPython |
| 交互几何/电子表格 | TI-Nspire/ClassPad/HP Prime 均有交互几何或电子表格应用 | Studio 有 Files/Examples/Reference/Settings/Themes/System/Help/Graphest/Data；无交互几何画板 | 中低优先级；Data 已把“只读表格”推进到可编辑/保存，交互几何仍空白 |
| 单位/财务/常数 | HP Prime/HP 50g 有单位换算、物理常数、财务 TVM | `kprog.cc` 有 MKSA/常数表；主机实测 `convert(1_m,_ft)`→3.28084_ft、`1_m+2_ft`→1.6096_m 可用；`convert(1_m,ft)` 报 Bad Argument Value；`annuity/npv/irr` 不在活动词法表 | 语法陷阱（单位需下划线前缀）需文档/入口修正；财务命令未核证，不应宣传可用 |
| 硬件/交互/连接 | 彩色触控大屏、可充电、USB/桌面软件、部分 WiFi；实体键盘 | 320×240 非触控 ST7789、无 WiFi（归档）、USB 串口 2 Mbps；实体键盘矩阵待做 | 硬件形态差距不能靠补命令消除；继续优化单色/调色板 UI、串口助手、PNG/数据导出 |
| 文件/导出 | 主流机保存变量/图片/程序，桌面软件导出 | 3D/2D/Graphest PNG、Data CSV 已落地；Studio Files 可看/删/查看与 PNG 元数据 | OBJ/CSV 3D 网格、通用 CSV 导入、SVG/PDF、批量导出是下一步 |

## 4. 下一阶段建议：仍未完成的高级功能（按投入产出排序）

### P0：短期最划算

1. **3D 导出 OBJ/CSV**：复用 `Plot3DScene` 的顶点/面/线段与当前旋转视角，`STO>` 或菜单导出 Wavefront OBJ（含面索引）与 CSV（x,y,z 或 x,y,z,band），并在 Studio Files 显示元数据。当前只有 320×240 PNG。
2. **高精度特殊函数（实数优先）**：在 `khighprec.cc` 的定点框架补 `Gamma/lgamma`（Stirling + 递推/反射）、`Zeta`（Euler–Maclaurin/η 级数）、`Bessel` 实数阶；再考虑复数 `erf`。先逐项主机对 SciPy/MPFR 参考值 + 真机 15/20/50 位回归，避免承诺全复平面。
3. **脚本文件 I/O 与示例库**：在 KhiCAS/Studio 侧提供受控的读/写/列目录/删除入口（限定 `/storage`、文本文件、大小上限、错误提示），把 15 个示例逐条纳入自动冒烟，并让脚本能读取 `/storage` 数据文件。当前脚本只能逐行执行内置示例，Data CSV 只服务于表格往返。

### P1：差异化与高阶计算

4. **复数阶 Bessel/Airy**：研究 AMOS 的裁剪或基于复平面级数/渐近展开的自写实现，先补 `BesselJ(ν,z)`/`Airy_Ai(z)` 复数分支与分支切割测试；若体积/时间不划算就明确列为限制，不半成品合入。用户已明确不考虑裁剪 AMOS 作为本轮路线。
5. **ODE 交互式方向场浏览器**：把 `plotfield` 与 `plotode` 合到一个界面，提供初值/参数编辑、方向场+多条解曲线叠加、步长/求解器选项与 PNG 导出；复用 Graph2d/自定义画布，而非重写 ODE 引擎。
6. **Data 表格增强**：支持更多行列/滚动、列名、公式或统计列、CSV 导入与错误行报告、拟合结果写回/残差展示；当前固定 5×4 且只能载入自己的 `/storage/table.csv`。
7. **统计分布/正交多项式补全**：在已有 JacobiP/Gegenbauer 上考虑 Laguerre/Hermite/Chebyshev 显式命令；补 hypergeometric、negative binomial、Kolmogorov–Smirnov 等，逐项主机/真机验证，不整包移植。

### P2：长期/高成本

8. **3D 深度功能**：隐式参数/参数化体积、透明度、裁剪平面、色图/光照选项、等高线数值标签、动画/GIF；这些需先评估 PSRAM/CPU 预算。
9. **交互几何画板**：点/线/圆/多边形/约束与键盘导航；当前无触控，需设计方向键+软键交互，投入较大。
10. **单位/财务命令核证与入口**：修正 `convert(1_m,ft)` 的语法陷阱、把 `_ft` 等下划线单位写进教程/补全别名；核证 `annuity/npv/irr` 是否能在当前裁剪中启用，再决定是否做财务界面。
11. **高级输出**：SVG/PDF/LaTeX 导出、时间戳批量导出、桌面分享；优先 SVG（体积小，可复用现有调色板绘制路径），不做重型排版引擎。

### 不建议现在做

- 不要为了“像桌面 CAS”而整包引入 AMOS/QUADPACK/ODEPACK 的 Fortran 运行时；先按单函数裁剪并量体积/性能。
- 不要把 Graphest 的 Rust 参考实现或其 rug/MPFR/Arb/FLINT 依赖编译进固件；当前 C++ 子集是 double 区间算术，不是任意精度证明。
- 不要恢复 WiFi/Web（已归档：发射脉冲导致背光闪烁，硬件供电/滤波未解决）。
- 不要把 `@@` Python-compat 宣称为 MicroPython；也不要把 TinyMT32 宣称为密码学随机源。
- 不要在没有主机/真机回归与补丁 `_pNN.py` 的情况下合入大模块；当前 5 MiB OTA 余量约 23%，仍应逐个合入并记录大小。

## 5. 关键来源（公开资料与本仓库证据）

- TI-Nspire CX II CAS 产品/生态页：<https://education.ti.com/en/products/calculators/graphing-calculators/ti-nspire-cx-ii-cx-ii-cas/ecosystem>；TI 微分方程求解器知识库：<https://education.ti.com/en/customer-support/knowledge-base/ti-nspire-family/product-usage/29650>；指南 PDF：<https://education.ti.com/-/media/42A26E4642F9441C94527A4833C02A97>
- Casio ClassPad II fx-CP400：<https://www.casio-intl.com/asia/en/calc/products/ClassPadIIfx-CP400/>；Casio 教育页：<https://edu.casio.com/intl/calculators/casgraphing/fxcp400/>
- HP Prime 快速入门：<https://ftp.hp.com/pub/calculators/Prime/Documentation/Calculator/EN/Quick_Start_Guide_EN_2017_11_20_1.pdf>；用户指南：<https://ftp.hp.com/pub/calculators/Prime/Documentation/Calculator/EN/User_Guide_EN_2018_01_12_1.pdf>；社区应用/3D 资料：<https://www.hpcalc.org/prime/>
- HP 50g 用户手册：<https://literature.hpcalc.org/official/hp50g-um-en.pdf>；HP 49/50 文档库：<https://www.hpcalc.org/hp49/docs/>
- Xcas/giac 官方文档：<https://www-fourier.univ-grenoble-alpes.fr/~parisse/giac/doc/en/cascmd_en/cascmd_en.html>；Maxima 文档分类：<https://maxima.sourceforge.io/docs/manual/Documentation-Categories.html>
- 本仓库第一手证据：`AGENTS.md` §0/§3.4/§4/§5，`docs/research/giac-port-audit.md` §9.15–§9.21，`docs/research/graphest-port.md`，`docs/research/netlib-cas-roadmap.md` §1–§2，`tools/test_giac_host.py`（255 用例），`tools/verify_khicas.py`（_p47 新增 2D/ODE/Graphest/Data/数值用例）。

> 注：本报告中的“主流机能力”是产品族级对比，具体固件/型号/地区版本可能不同；本机结论以仓库代码、主机探针和真机日志为准。
