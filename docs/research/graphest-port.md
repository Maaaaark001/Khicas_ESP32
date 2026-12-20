# Graphest 裁剪移植与原生高级绘图（_p47，_p48/_p49 更新）

> 状态：2026-12-20。Graphest（Rust/GrafEQ 风格关系绘图器）在本项目中**仅作为算法参考与测试表达式来源**；没有编译、链接或运行任何 Rust crate，也没有引入 rug/gmp-mpfr、Arb、FLINT 或 FFTW。ESP32 固件内是一份独立的 C++17 子集 `firmware/components/ce_ui/graphest_core.cc`，使用 IEEE-754 double 区间算术。

## 1. 入口与交互

- Studio 单页 3×3 启动器首行第 2 项 **Graphest**（独立于 KhiCAS 的 `plot`/`plotparam` 图形窗口）；_p48 同一页还包含首行第 3 项 Data，已取消首页分页与原独立 Themes 应用（主题移入 Settings 第 1 行）。
- `F1 Edit`：表达式编辑页（字符逐键输入；`Enter` 绘图、`DEL` 退格、`AC` 清空、`Esc` 取消）；解析失败时保留编辑页并显示错误。
- 绘图页：`F2` 放大、`F3` 缩小、`F4` 切换 10 个内置关系示例（_p48 新增 2 个多关系预设）、方向键平移、`STO>` 导出 `/storage/graphest.png`（320×240 8-bit 调色板 PNG）、`F5` 退出回启动器。
- _p48 起编辑框支持最多 **4 条用分号分隔的关系**（如 `y=sin(x); y=cos(x); y=x/3`），每条关系独立用不同颜色绘制，并增加轴名 x/y、外向刻度线与 x/y 数值刻度；空关系/多余分号忽略，超过 4 条截断。
- _p49：底部刻度/轴名布局修复。渲染逻辑网格改为 126×78（仍 2×2 px 输出，252×156），图框 x=34..285、y=34..189；刻度线 y=190..193，x 刻度数字 y=192..204，y=205..213 留空，Studio 底栏 y=214 起不再遮挡。x 轴名跟随真实 y=0 横轴右端上方（近顶时放下方），y 轴名跟随真实 x=0 竖轴顶部右侧；旧顶角位置不再放轴名。
- 默认表达式 `x^2+y^2=1`，窗口 `[-3,3]×[-2,2]`；内置示例包括 `sin(x)=cos(y)`、`x^2+y^2<=1`、`abs(x)+abs(y)<2`、`y=sin(x) and y>x/2`、`y>=floor(x)`、`x*y<1`、`0<x<1 and abs(y)<0.5`。
- 裁剪后的区间渲染核心可接受任意逻辑宽高（上限 512×512），Graphest Studio 实际使用 126×78 逻辑单元、每单元 2×2 像素填充到 x=34..285、y=34..189；下方刻度标签到 y=204，Studio 主题底栏自 y=214 起。_p48 的四张 truth map 最初为 144×84 字节/张（约 48 KB）；_p49 改为 126×78 字节/张，合计 39,312 B，仍用 `heap_caps_calloc(..., MALLOC_CAP_SPIRAM)` 分配在 PSRAM，退出时 `heap_caps_free`；不能改成 `.bss`/内部 SRAM 静态数组，否则把 KhiCAS 内部空闲压到约 62 KB，32 KB 任务栈创建失败。

## 2. 核心算法（Tupper SIGGRAPH 2001 思路的精简实现）

1. **词法/语法**：递归下降，支持隐式乘法（`2y`、`sin(x)cos(y)`、`(x+1)(x-1)`）、右结合幂、一元负号、链式比较（`0<x<1`）、`and/or/not`、`|x|` 绝对值。函数：`sin cos tan asin acos atan sinh cosh tanh exp ln log log10 sqrt abs floor ceil sign min max`；常量 `pi e tau`。
2. **区间算术**：每个子表达式得到 `[lo,hi]`；四则运算、整数幂和 `sqrt/exp/ln/abs/floor/ceil/sign` 使用保守端点/单调区间；三角/双曲/反函数对极值点、极点（如 `tan` 的 `π/2+kπ`）、定义域（如 `ln`、`asin`）返回 whole/保守范围。`finish()` 用 `nextafter` 对常规运算向外舍入；libm 超越函数额外按端点/极值保守放宽。
3. **可靠分类**：对矩形区域做三值判定：`false`（全部不满足）、`true`（全部满足）、`unknown`（不确定）。`true` 直接填色；`false` 跳过；`unknown` 沿较长像素方向二分，直到单像素后取中心点采样，采样成功填 `yes`，否则标 `maybe`。这样隐式方程（如 `sin(x)=cos(y)`）和不等式区域都不会因为粗网格采样而漏掉曲线。
4. **结果三态**：0=确定无解（背景）、2=确定满足（绿/青色填充）、1=不确定（橙色边界）。在 160×90 网格下默认示例耗时通常 <0.3 s（主机测试 128×96 的圆约 1111 次区间求值；ESP32 上因浮点/循环较慢但可交互）。

## 3. 已支持表达式与限制（诚实边界）

- **支持**：二元关系 `= == != < <= > >=`；逻辑 `and or not && || !`；链式比较；实变量 `x,y`；上述初等函数；整数/小数常量；隐式/显式方程与不等式区域；带绝对值/取整/分段式关系（`floor`、`ceil`、`sign`、`min`、`max`）。
- **不支持/限制**：没有复数变量、参数方程、极坐标或 3D；没有 `gcd`、求和、自定义函数定义；不提供任意精度形式化证明（不是 Arb/GraPH）。区间为 double + nextafter/libm 保守包络，有限分辨率与 1,600,000 节点预算（超预算区域标为不确定），因此极小特征、极窄带或病态定义域可能只显示 `maybe` 或漏检。
- 显示语义：单关系时确定满足区域用绿色、`maybe` 用橙色；_p48 多关系时各条曲线使用不同高饱和颜色并叠加数值刻度，背景为主题表面色；坐标轴用主题 muted 色叠加。`GraphestResult` 给出 yes/maybe/none 像素计数与区间求值次数，可做主机单元测试。
- `Graphest` 应用与 KhiCAS 绘图命令共存：KhiCAS 的 `plot`/`plotparam`/`plotpolar`/`plotfield`/`plotode` 继续用 giac 的 Graph2d；Graphest 是高级隐式/不等式绘图的独立 Studio 应用。

## 4. 源码与测试

- `firmware/components/ce_ui/graphest_core.h`：C 接口 `graphest_check_parse`、`graphest_render`、`GraphestResult`。
- `firmware/components/ce_ui/graphest_core.cc`：解析器 + 区间算术 + 自适应细分（约 21 KB）。
- `firmware/components/ce_ui/ce_graphest.cc`：Studio 应用（编辑页、最多 4 关系分色、轴名/刻度、10 个预设、缩放平移、PNG 导出，PSRAM truth maps；_p49 紧凑布局/底栏避让/轴名贴真实零轴）。
- `firmware/components/ce_ui/ce_table.cc`：Data 表格应用（5×4 数值表、统计、CSV `/storage/table.csv` 保存/载入）。
- `tools/verify_khicas.py` 的 S 组覆盖 Graphest 渲染/编辑/不等式/预设/缩放/平移/导出/退出与 Data 表格/CSV；B 组覆盖 KhiCAS 2D 参数/极坐标/ODE/PNG 导出与 3D 填色等高线/色标/刻度。主机 `tools/test_giac_host.py` 不含 GUI 像素测试。

## 5. 参考

- `Graphest/`（仓库内参考实现，Rust；未编译）；`Graphest/README.md` 说明其实现 Tupper SIGGRAPH 2001 算法 1.1–3.2 等。
- `Graphest/thesis/SIGGRAPH2001_Tupper.pdf` 与 `Graphest/thesis/thesis.pdf`（只阅读作为算法说明，未复制其代码）。
- 本项目没有把 Rust 源码、crate 或 Cargo 构建引入固件工具链。
