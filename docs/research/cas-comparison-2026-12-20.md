# KhiCAS@ESP32-S3 与主流高级 CAS 计算器对比（2026-12-20 更新）

> 本报告更新 [`netlib-cas-roadmap.md`](netlib-cas-roadmap.md) 中 2026-12-19 的调研：那一版的“缺口”多数已在 _p39–_p46 落地。本文以仓库当前固件（_p46 工作树，0x3c86f0 ≈3.97 MB）和真机验证为依据，对比 TI-Nspire CX II CAS、Casio ClassPad II fx-CP400、HP Prime、HP 50g 等主流高级 CAS 计算器，并给出下一阶段可执行的优先级。主流机型只列公开产品页/官方指南可核证的能力族，不把不同固件版本的小差异当作结论。

## 1. 结论摘要

- **计算内核已不再只是“基础计算器”**：活动词法表 760 条命令，覆盖高精度实数/复数、四元数、特殊函数（Cephes Airy/Bessel/misc/ellf）、随机数与分布、线性/非线性最小二乘、样条、符号微积分、线性代数、Laplace/Z 变换、ODE 命令等。p39–p46 的 217 个主机用例与真机回归是证据。
- **p46 的最大短板补强是 3D 与导出**：现在有高度场 `plot3d`、参数曲面 `plotparam3d`、隐式等值面 `implicitplot3d`（`plot3d` 方程重载）、等高线 `plotcontour3d`，以及 `STO>` 导出 320×240 调色板 PNG 到 `/storage/plot3d.png`，Studio Files 可识别 PNG 并显示大小/元数据。
- **与主流高级 CAS 的差距主要在交互式绘图深度、特殊函数分支、编程生态和硬件形态**，而不是四则运算或基础微积分：主流机的隐式/参数 2D 绘图、交互几何、电子表格、Python/Lua/TI-Basic 编程、触控彩色屏和连接生态更成熟；本机 320×240 无触控、无 WiFi，脚本是 giac 的 `@@` Python-compat 子集。
- **最值得做的下一批**：P0 先补 2D 高级绘图（隐式/参数/极坐标/不等式）与 3D 质量（填色等高线、色标、坐标刻度、导出 CSV/OBJ）；P1 做复数/非整数阶 Airy/Bessel、高精度特殊函数、ODE 方向场/斜率场与解曲线、单位/财务命令核证；P2 再考虑交互几何、更多统计分布、脚本库/文件 I/O。

## 2. 本机当前能力（p46 基线）

| 功能族 | 现状 | 证据/备注 |
|---|---|---|
| 符号/数值 CAS | 760 条活动命令；展开、因式、化简、极限、级数、求和、积分、方程求解、线性代数、统计、Laplace/Z 变换 | `giac-port/static_lexer.h`；主机 217 用例；真机 _p45 247 项基线，p46 新增 3D/导出测试 |
| 高精度 | 15–120 位软件定点 `evalf`（tommath，无 MPFR）：实数与复数四则、初等函数、幂、LambertW 主支（复数下支仅实数）；精确整数/有理/i 才保证满精度 | `khighprec.cc`；`_DOUBLE_` 字面量仍 double；特殊函数高精度未接入 |
| 特殊函数 | 实数双精度 `Airy_Ai/Bi`、整数阶 `BesselJ/Y/I/K`、`Si/Ci/Ei/Shi/Chi/Dawson/FresnelS/C/expn/polylog`、`EllipticK/E/F`、`JacobiSN/CN/DN/AM`；`lgamma/ugamma/harmonic/LambertW/is_matrix` | Cephes 2.8 裁剪；复数/非整数阶 Bessel 与复数 Airy 仍缺 |
| 数值优化/插值 | 线性/约束 `lsq` 保留；非线性 Levenberg–Marquardt（weights/fixed/tol/maxfev/info 诊断）；符号 `spline`（端点、外推） | 实数双精度；没有完整统计诊断/置信区间 |
| 随机数 | 每 context TinyMT32，熵播种、`srand(seed/state)`、`randseed/randstate`、`randperm`、无放回/有放回/加权 `sample`；Poisson/几何/卡方/t/F 等分布已有 | TinyMT32 非密码学安全；默认固定种子 1234567，首次随机或 `srand()` 可硬件熵初始化 |
| 2D 绘图 | `plot(sin(x))` 等标准函数图、主题底栏避让；M 组 2D 输入回归 | 尚未提供 p46 同级的隐式/参数/极坐标/不等式绘图 |
| 3D 绘图 | `plot3d` 高度场（默认 21×21，上限 121×81）、`plotparam3d`（默认 17×17，3..41）、`implicitplot3d`/方程重载（默认 11³，5..19）、`plotcontour3d`（默认 31×31，5..61，levels 2..32） | 自定义画家算法；`F1` Wire/Thick、F2/F3 缩放、F4 坐标轴、F5 重置、方向键旋转、Exit 退出；隐式用 marching tetra，等高线用 marching squares；`STO>` 导出 PNG |
| 导出/文件 | 3D 视图 `STO>` 保存 `/storage/plot3d.png`（8-bit 调色板 320×240）；Studio Files 显示 PNG 大小，View 显示图片元数据 | 仅 PNG；没有 CSV/OBJ/SVG、动画或分享 |
| 脚本/UI | KhiCAS 菜单/主题化底栏/Studio 启动器与 11 个示例；`.py` 用 giac `@@` Python-compat 逐行执行 | 非 MicroPython；无 import/标准库；无触控/实体键盘矩阵（待办） |

## 3. 对比矩阵（功能族视角）

| 能力族 | 主流高级 CAS 的代表能力 | KhiCAS@ESP32-S3 现状 | 差距/判断 |
|---|---|---|---|
| CAS 语言与符号核心 | TI-Nspire CX II CAS 的 CAS 与数学功能；ClassPad II 的 CAS/几何/统计；HP Prime 基于 Xcas/giac 的 CAS；HP 50g 的 RPL/CAS | giac 内核 + 760 活动命令，保留上游大量符号算法 | 基础核心接近“便携 CAS”而非简单计算器；真正的差距在交互、生态与边界覆盖 |
| 任意精度 | HP Prime CAS、Maxima/桌面 CAS 的任意精度数值 | 15–120 位定点软件实现；实数+复数初等函数与 LambertW；无 MPFR | 中高；继续扩展高精度特殊函数、更多分支和精度上限，需控制 RAM/体积 |
| 2D 高级绘图 | HP Prime Advanced Graphing/隐式关系；TI-Nspire/ClassPad 的参数、极坐标、几何作图；各机统计图 | 标准函数图可用；隐式/参数/极坐标/不等式/方向场缺 | **高优先级**；用户从主流机迁移时最直观的缺口之一 |
| 3D 绘图 | HP Prime 等支持 3D 函数/参数图与旋转缩放；桌面 CAS 有隐式等值面、光照、色图、裁剪、动画 | p46 已有高度场/参数/隐式等值面/等高线 + 旋转/缩放/线框/轴/重置 + PNG | 已从“没有”变为“可用的移动 3D”；仍缺填色等高线、色标/刻度、透明度、光照参数、裁剪、动画、OBJ/CSV |
| 特殊函数/复数域 | Mathematica/Maxima/HP Prime 覆盖复数阶 Bessel、Airy、超几何、高精度特殊函数 | 实数 Airy/整数阶 Bessel、Cephes misc/ellf、复数 polylog；复数/非整数 Bessel 与复数 Airy 缺；特殊函数高精度缺 | 中高价值/中高成本；AMOS 或自写，不能假装已有 |
| 微分方程 | TI-Nspire 有数值微分方程求解器；HP Prime/giac 有 `desolve/odesolve`；主流机提供斜率场/方向场/解曲线交互 | 上游 `desolve`/`odesolve`/`laplace`/`ztrans` 已在主机验证；缺斜率场/方向场绘图包装与更多真机回归 | **高价值/中成本**；把已有引擎接到绘图/UI 比移植新求解器更划算 |
| 线性代数/统计/拟合 | 主流机有矩阵、特征值、统计回归、分布函数；HP Prime/ClassPad 还有电子表格/数据应用 | 线性代数、统计、分布已有；非线性最小二乘/样条/复数 polylog 已补；无电子表格 UI 的完整数据生态 | 数值引擎已较全；下一步补数据导入导出与拟合诊断 |
| 编程与脚本 | TI-Nspire 的 TI-Basic/Lua/Python；HP Prime 的 PPL/Python；HP 50g 的 RPL；ClassPad 的 Basic | `@@` Python-compat 逐行执行；无 MicroPython、无 import/模块/标准库；KhiCAS 脚本编辑器可用 | 生态差距明显；完整 MicroPython 重，优先做脚本库/文件 I/O/错误诊断与示例 |
| 交互几何/电子表格 | TI-Nspire/ClassPad/HP Prime 均有交互几何或电子表格应用 | Studio 有 Files/Examples/Reference/Settings/Themes/System/Help；无交互几何画板；电子表格 UI 未成产品 | 中低优先级；上游 giac 几何命令可先做批处理式支持 |
| 单位/财务/常数 | HP Prime/HP 50g 有单位换算、物理常数、财务 TVM | `kprog.cc` 有 MKSA/常数表但主机 `convert(1_m,ft)` 报 Bad Argument Value；`annuity/npv/irr` 不在活动词法表 | 先核证正确语法与编译开关，再考虑小命令；财务 UI 低优先 |
| 硬件/交互/连接 | 彩色触控大屏、可充电、USB/桌面软件、部分带 WiFi；实体键盘 | 320×240 非触控 ST7789、无 WiFi（已归档，避免背光闪烁）、USB 串口 2 Mbps；实体键盘矩阵待做 | 硬件形态差距不能靠补命令消除；继续优化单色/调色板 UI、串口助手、PNG 导出 |
| 文件/导出 | 主流机可保存变量/图片/程序，桌面软件可导出 | 3D PNG 导出已落地；Studio Files 可看/删/查看；无 CSV/OBJ/SVG/PDF、无批量导出 | 导出多格式是低成本高感知的下一步 |

## 4. 下一阶段建议（按投入产出排序）

### P0：短期最划算（低成本、直接可感知）

1. **3D 质量补完**：填色等高线（contour fill）+ 色标/刻度数值 + 可开关坐标标签/刻度 + 可调分辨率/光照；导出当前网格为 CSV（x,y,z）与 Wavefront OBJ。复用现有 `Plot3DScene`，无需新算法库。
2. **2D 高级绘图**：先做 `plotimplicit(F(x,y),x=a..b,y=c..d)`（marching squares 已有可复用）、参数曲线 `plotparam([x(t),y(t)],t=...)`、极坐标与简单不等式/区域填充；复用 `ce_screen_export_png` 导出 2D PNG。
3. **ODE 可视化包装**：把已有 `odesolve`/`desolve` 数值解接到折线图，新增方向场/斜率场（在网格上画短线段）；这是主流 TI/HP 用户最常用的“高级功能”之一。
4. **导出/文件体验**：为导出文件提供固定名称与覆盖确认、在 Studio 增加 PNG 预览/删除入口，避免用户找不到 `/storage/plot3d.png`；为 3D 截图增加时间戳文件名可作为后续项。

### P1：差异化与高阶计算（中等成本）

5. **复数/非整数阶 Bessel 与复数 Airy**：研究 Netlib AMOS（Fortran）裁剪或基于复平面级数/渐近展开的自写实现；先补 `BesselJ(nu,z)`/`Airy_Ai(z)` 的复数分支与分支切割测试。若体积/时间不划算，明确列为限制而不是半成品。
6. **高精度特殊函数**：在现有 tommath 定点框架上接 `Gamma/lgamma/erf/zeta` 等；优先支持实轴常用点，避免承诺全复平面。
7. **数值算法扩展**：线性/非线性拟合的置信区间与残差图、样条边界条件选项、数值积分误差控制/更多求积规则；这些与现有 `lsq/spline/intgab` 一脉相承。
8. **单位/财务/常数核证**：查清 `convert(1_m,ft)` 失败原因（语法、宏或入口）；验证通过后再考虑 `annuity/npv/irr` 等小命令；不要在未核证时宣传可用。

### P2：长期/高成本（按需求取舍）

9. **交互几何/电子表格 UI**：可先做只读数据表/批量统计，再考虑触控画板；当前 320×240 无触控，投入大。
10. **脚本生态**：增加内置脚本库、文件读写/错误信息、循环/函数示例；完整 MicroPython 运行时与标准库不建议在当前固件体积/内存下贸然引入。
11. **更多统计分布/正交多项式/数论**：`hypergeometric`、Kolmogorov–Smirnov、JacobiP/Gegenbauer、更多数论命令；按需求逐个验证，不整包移植。
12. **高级输出**：SVG/PDF/LaTeX 导出、动画/GIF 录制；优先 SVG（体积小、可复用调色板绘制路径）而非重型排版引擎。

### 不建议现在做

- 不要为了“像桌面 CAS”而整包引入 AMOS/QUADPACK/ODEPACK 的 Fortran 运行时；先按单函数裁剪并量体积/性能。
- 不要恢复 WiFi/Web（已归档：发射脉冲导致背光闪烁，硬件供电/滤波未解决）。
- 不要把 `@@` Python-compat 宣称为 MicroPython；也不要把 TinyMT32 宣称为密码学随机源。
- 不要在没有主机/真机回归与补丁 `_pNN.py` 的情况下合入大模块；OTA 余量约 24%，仍应逐个合入并记录大小。

## 5. 关键来源（公开资料）

- TI-Nspire CX II CAS 产品/生态页：<https://education.ti.com/en/products/calculators/graphing-calculators/ti-nspire-cx-ii-cx-ii-cas/ecosystem>；TI 微分方程求解器知识库：<https://education.ti.com/en/customer-support/knowledge-base/ti-nspire-family/product-usage/29650>；指南 PDF：<https://education.ti.com/-/media/42A26E4642F9441C94527A4833C02A97>
- Casio ClassPad II fx-CP400：<https://www.casio-intl.com/asia/en/calc/products/ClassPadIIfx-CP400/>；Casio 教育页：<https://edu.casio.com/intl/calculators/casgraphing/fxcp400/>
- HP Prime 快速入门：<https://ftp.hp.com/pub/calculators/Prime/Documentation/Calculator/EN/Quick_Start_Guide_EN_2017_11_20_1.pdf>；用户指南：<https://ftp.hp.com/pub/calculators/Prime/Documentation/Calculator/EN/User_Guide_EN_2018_01_12_1.pdf>；社区应用/3D 资料：<https://www.hpcalc.org/prime/>
- HP 50g 用户手册：<https://literature.hpcalc.org/official/hp50g-um-en.pdf>；HP 49/50 文档库：<https://www.hpcalc.org/hp49/docs/>
- Xcas/giac 官方文档：<https://www-fourier.univ-grenoble-alpes.fr/~parisse/giac/doc/en/cascmd_en/cascmd_en.html>；Maxima 文档分类：<https://maxima.sourceforge.io/docs/manual/Documentation-Categories.html>
- 本仓库第一手证据：`AGENTS.md` §0/§3.4/§4/§5，`docs/research/giac-port-audit.md` §9.15–§9.20，`docs/research/netlib-cas-roadmap.md` §1–§2，`tools/test_giac_host.py`（217 用例），`tools/verify_khicas.py`（p46 新增 3D/导出用例）。

> 注：本报告中的“主流机能力”是产品族级对比，具体固件/型号/地区版本可能不同；本机结论以仓库代码、主机探针和真机日志为准。
