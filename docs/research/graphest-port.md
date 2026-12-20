# Graphest 裁剪移植与原生高级绘图（_p47，_p50 更新）

> 状态：2026-12-20。Graphest（Rust/GrafEQ 风格关系绘图器）在本项目中**仅作为算法参考与测试表达式来源**；没有编译、链接或运行任何 Rust crate，也没有引入 rug/gmp-mpfr、Arb、FLINT 或 FFTW。ESP32 固件内是一份独立的 C++17 子集 `firmware/components/ce_ui/graphest_core.cc`，使用 IEEE-754 double 区间算术。

## 1. 入口与交互

- Studio 单页 3×3 启动器首行第 2 项 **Graphest**（独立于 KhiCAS 的 `plot`/`plotparam` 图形窗口）；_p48 同一页还包含首行第 3 项 Data，已取消首页分页与原独立 Themes 应用（主题移入 Settings 第 1 行）。
- _p50 五键菜单（主屏底栏 `Func | Window | Disp | Export | View`）：`F1` Formula 打开编辑器（Enter/F1 绘图、DEL 删除光标前字符、AC 清空、Left/Right 移动蓝色光标并在光标处插入；编辑器内 F2 或 F4 打开 10 个 Examples，选中先载入编辑框，再按 Enter 才应用表达式和该示例窗口；手工改动取消待应用窗口，Esc 取消恢复原状态）；`F2` Window 提供 xmin/xmax/ymin/ymax 数值输入（严格 `strtod`、边界顺序校验）、Zoom in/out、Reset view、Orthonormalize、Show axes；`F3` Display 提供 **Precision 1/2/3/4 px** 及缩放/复位/等比例；`F4` Export 保存 `/storage/graphest.png`（toast 字节数）；`F5` View 提供 Show axes、Pan right/left/up/down。主屏 `+/-` 中心缩放（窗口×0.7 或 ×1/0.7），`*` 复位、`/` 等比例、方向键平移、`STO>` 直接导出；QUIT/EXIT/AC/MENU 正常退出并释放 PSRAM，菜单/编辑器中的 QUIT 也退出整个 App。
- 示例列表只从 F1 编辑器进入；10 个内置关系含 2 个多关系预设（`y=sin(x); y=cos(x); y=x/3` 与 `x^2+y^2=4; y=x; y=-x`）。窗口手动修改立即重绘；Reset 对示例回到其预设窗口，手改公式回到默认 [-3,3]×[-2,2]。
- _p48 起编辑框支持最多 **4 条用分号分隔的关系**（如 `y=sin(x); y=cos(x); y=x/3`），每条关系独立用不同颜色绘制，并增加轴名 x/y、外向刻度线与 x/y 数值刻度；空关系/多余分号忽略，超过 4 条截断。
- _p49：底部刻度/轴名布局修复。渲染逻辑网格改为 126×78（仍 2×2 px 输出，252×156），图框 x=34..285、y=34..189；刻度线 y=190..193，x 刻度数字 y=192..204，y=205..213 留空，Studio 底栏 y=214 起不再遮挡。x 轴名跟随真实 y=0 横轴右端上方（近顶时放下方），y 轴名跟随真实 x=0 竖轴顶部右侧；旧顶角位置不再放轴名。
- 默认表达式 `x^2+y^2=1`，窗口 `[-3,3]×[-2,2]`；内置示例包括 `sin(x)=cos(y)`、`x^2+y^2<=1`、`abs(x)+abs(y)<2`、`y=sin(x) and y>x/2`、`y>=floor(x)`、`x*y<1`、`0<x<1 and abs(y)<0.5`。
- **p50 逐像素 truth map 与精度**：裁剪核心可接受任意逻辑宽高（上限 512×512）；Studio 改 `GP_W=252, GP_H=156, GP_PX=1`，即每逻辑格=1 屏幕像素，图框仍 x=34..285、y=34..189，底部刻度标签到 y=204，Studio 底栏自 y=214 起。四张 truth map 从 _p49 的 39,312 B 升到 **157,248 B**，仍用 `heap_caps_calloc(..., MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)` 在 PSRAM 分配，退出 `heap_caps_free`；不能改成 `.bss`/内部 SRAM 静态数组，否则会把 KhiCAS 内部空闲压到约 62 KB，32 KB 任务栈创建失败。
- **精度设置语义**：`s_precision`（默认 1）传给 `graphest_render_ex(..., min_px, ...)`，是自适应细分的最小分类/绘制像素区域边长（1..4 px；核心允许 1..8）。达到 `ix1-ix0<=min_px && iy1-iy0<=min_px` 后用中点判定并整块填 2(yes)/1(maybe)，否则继续二分较长方向。默认 1 px 时初始圆橙/绿=320/112 px（旧 2×2 格橙 644），2 px 橙 618 px，3/4 px 更粗（p4 橙约 1108）；F3 Display 菜单的 [x] 显示当前档，选择即重绘。

## 2. 核心算法（Tupper SIGGRAPH 2001 思路的精简实现）

1. **词法/语法**：递归下降，支持隐式乘法（`2y`、`sin(x)cos(y)`、`(x+1)(x-1)`）、右结合幂、一元负号、链式比较（`0<x<1`）、`and/or/not`、`|x|` 绝对值。函数：`sin cos tan asin acos atan sinh cosh tanh exp ln log log10 sqrt abs floor ceil sign min max`；常量 `pi e tau`。
2. **区间算术**：每个子表达式得到 `[lo,hi]`；四则运算、整数幂和 `sqrt/exp/ln/abs/floor/ceil/sign` 使用保守端点/单调区间；三角/双曲/反函数对极值点、极点（如 `tan` 的 `π/2+kπ`）、定义域（如 `ln`、`asin`）返回 whole/保守范围。`finish()` 用 `nextafter` 对常规运算向外舍入；libm 超越函数额外按端点/极值保守放宽。
3. **可靠分类**：对矩形区域做三值判定：`false`（全部不满足）、`true`（全部满足）、`unknown`（不确定）。`true` 直接填色；`false` 跳过；`unknown` 沿较长像素方向二分，直到当前区域两边都 ≤`g_min`（默认 1 px，由精度设置控制）后取中心点采样：采样成功整块填 `yes`，否则整块标 `maybe`；`g_min` 越大区域越粗。这样隐式方程（如 `sin(x)=cos(y)`）和不等式区域都不会因为粗网格采样而漏掉曲线。
4. **结果三态**：0=确定无解（背景）、2=确定满足（绿/青色填充）、1=不确定（橙色边界）。在 160×90 网格下默认示例耗时通常 <0.3 s（主机测试 128×96 的圆约 1111 次区间求值；ESP32 上因浮点/循环较慢但可交互）。

## 3. 已支持表达式与限制（诚实边界）

- **支持**：二元关系 `= == != < <= > >=`；逻辑 `and or not && || !`；链式比较；实变量 `x,y`；上述初等函数；整数/小数常量；隐式/显式方程与不等式区域；带绝对值/取整/分段式关系（`floor`、`ceil`、`sign`、`min`、`max`）。
- **不支持/限制**：没有复数变量、参数方程、极坐标或 3D；没有 `gcd`、求和、自定义函数定义；不提供任意精度形式化证明（不是 Arb/GraPH）。区间为 double + nextafter/libm 保守包络，有限分辨率与 1,600,000 节点预算（超预算区域标为不确定），因此极小特征、极窄带或病态定义域可能只显示 `maybe` 或漏检。
- 显示语义：单关系时确定满足区域用绿色、`maybe` 用橙色；_p48 多关系时各条曲线使用不同高饱和颜色并叠加数值刻度，背景为主题表面色；坐标轴用主题 muted 色叠加。`GraphestResult` 给出 yes/maybe/none 像素计数与区间求值次数，可做主机单元测试。
- `Graphest` 应用与 KhiCAS 绘图命令共存：KhiCAS 的 `plot`/`plotparam`/`plotpolar`/`plotfield`/`plotode` 继续用 giac 的 Graph2d；Graphest 是高级隐式/不等式绘图的独立 Studio 应用。

## 4. 源码与测试

- `firmware/components/ce_ui/graphest_core.h`：C 接口 `graphest_check_parse`、`graphest_render`、`graphest_render_ex(..., int min_px, ...)`、`GraphestResult`。
- `firmware/components/ce_ui/graphest_core.cc`：解析器 + 区间算术 + 自适应细分（约 21 KB）。
- `firmware/components/ce_ui/ce_graphest.cc`：Studio 应用（_p50 五键菜单、公式光标编辑器、数值窗口输入、1–4 px 精度、最多 4 关系分色、轴名/刻度、10 个示例、缩放平移、PNG 导出、QUIT 释放 PSRAM truth maps；_p49 紧凑布局/底栏避让/轴名贴真实零轴）。
- `firmware/components/ce_ui/ce_table.cc`：Data 表格应用（5×4 数值表、统计、CSV `/storage/table.csv` 保存/载入）。
- `tools/verify_khicas.py` 的 S 组（_p50 预期 14 项）覆盖 Graphest 精度菜单/P1→P2 粗化/恢复、公式光标插入/不等式、窗口数值编辑/缩放/平移/导出/QUIT、示例菜单/多关系分色/退出，以及 Data 表格/CSV；B 组（预期 31 项）含新增 2D 缩放/F5 平移重采样与参数/极坐标/ODE/PNG/3D 填色检查。_p50 按用户要求只跑相关探针 5/5 PASS，未跑全套。主机 `tools/test_giac_host.py` 不含 GUI 像素测试。

## 5. 参考

- `Graphest/`（仓库内参考实现，Rust；未编译）；`Graphest/README.md` 说明其实现 Tupper SIGGRAPH 2001 算法 1.1–3.2 等。
- `Graphest/thesis/SIGGRAPH2001_Tupper.pdf` 与 `Graphest/thesis/thesis.pdf`（只阅读作为算法说明，未复制其代码）。
- 本项目没有把 Rust 源码、crate 或 Cargo 构建引入固件工具链。
