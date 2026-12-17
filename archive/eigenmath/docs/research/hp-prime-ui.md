# HP Prime UI 规范研究 → 可执行规格

> 用途：给 240×320 竖屏 ST7789 的手持 CAS 计算器（ESP32-S3，内核 Eigenmath C 版）做 UI 决策依据。
> 工作语言：中文。所有"未验证"标记的条目都表示文字资料里拿不到、只能靠模拟器/真机确认的。
> 资料来源（按可信度）：
> - **HP Prime User Guide, Third Edition (2017-12), 761 页**，纯文本在本机 ../../ux/hpguide.txt（pymupdf 导出，图片型键帽名全部丢失，用文字规则代替）。页码引用都指这份。
> - **HP Prime Virtual Calculator User Guide (2015-04)**，纯文本在 ../../ux/emulator_help.txt。
> - 开源复刻/模拟器源码：telecomadm1145/PrimeU2（HLE，V1/V2/G1 固件 20250915）、maikopruett/Lefony-OS（G2 原生固件，i.MX6ULL，README 明说 "Prime G1 is not a supported target"）、BeatSkip/WasmPrime（G2 wasm）。网络只通 GitHub API 与 gitee，wikipedia/bing/anysearch 均超时，外部资料以 GitHub README 为准。

---

## 1. Prime 屏幕布局（文字核实部分）

手册 p.54–55「Sections of the display」把 Home 屏分成**四区**（CAS 屏同构）：

| 区 | 内容（手册原文要点） |
|---|---|
| 标题条 title bar | 屏幕名或当前 App 名（例：Function）；右侧显示**时间、电池、若干设置符号（annunciator）**；点标题条右侧打开 Quick Settings 菜单（改角度模式、开日历、连无线） |
| 历史 history | 过去计算的记录；上下滚动回看 |
| 输入行 entry line | 正在输入/修改的对象 |
| 软键菜单 menu buttons | 与当前显示相关的选项；点按选择；**不选而关闭菜单按取消键** |

四区自上而下：**标题条 → 历史 → 输入行 → 软键行**。输入行紧贴按键区，结果从输入行**向上**生长——这与本项目 docs/05-ui-sim.md 已采用的顺序一致（当时就是照 HP 手册 p.54/77 排的）。

### 1.1 顶栏 annunciator（手册 p.54–55 表格，符号颜色是官方给的）

| 符号 | 颜色 | 含义 | 本项目对应 |
|---|---|---|---|
| ° | 柠檬绿 | 角度模式 = 度 | F5 切换，RAD/DEG 显示（现为白字，建议改柠檬绿） |
| π | 柠檬绿 | 角度模式 = 弧度 | 同上 |
| S | 青 | Shift 激活（键面蓝色功能待发） | 无 Shift 键 → 不实现，状态机里留位 |
| CAS | 白 | 在 CAS 视图而非 Home | 标题条左侧 "CAS" 白字（已有） |
| A...Z | 橙 | Alpha 激活，下一键出大写（Home）/ Alpha-Shift（CAS） | 无 Alpha 键 → 不实现 |
| a...z | 橙 | 同上小写 | 同上 |
| U | 黄 | 用户键盘激活（自定义对象） | 不实现 |
| 时间 | — | 默认 24 小时制 | ui_clock_text() 已有 |
| 电池 | 绿底灰边 | 电量 | ESP32 无电池 → 不实现；或改成"USB 供电"指示 |

布局规则：annunciator **全部在标题条右侧**，时间/电池在最右；CAS 字样在**左侧**（p.97「CAS appears in white at the left of the title bar」）。

### 1.2 软键行（p.58–59「Context-sensitive menu」）

- 占据**屏幕底行**；选项随当前视图变。
- 两种按钮：**菜单按钮**（顶端方角 → 弹子菜单）与**命令按钮**（圆角 → 直接执行命令）。
- **只能触摸激活**（p.68 NOTE：底部按钮排仅触摸有效）→ 键盘设备必须给等效按键。
- CAS 视图固定四个按钮（p.97）：sto（存变量）、simplify（化简）、copy（历史项→输入行）、View（全屏查看，横向+纵向滚动，textbook 排版）。
- Symbolic 视图按钮（p.126）：Edit（复制定义到输入行）、直接键入即新增定义、Select（勾选/取消）、X/Y/T/θ/N 独立变量键、=（Solve 专用）、View、Check（重算依赖定义）。
- Plot 视图按钮（p.141）：Zoom 菜单、Trace 开关、Goto（跳到某 x 值）、分析菜单、Definition（显示/编辑当前定义）、开关按钮（隐藏/显示其余按钮）。**光标坐标显示在屏幕底部**（p.91、p.155）。
- Numeric 视图按钮（p.152）：改步长（Zoom）、Edit、复制到输入行、跳项、排序、列定义、More 菜单（插入/删除/选择/交换端点/含表头/选择模式/字号）。
- **软键数量**：文字版手册没写死个数（插图丢失）；G2 实机常见 6 键（f1–f6），模拟器键位映射表里有 f1–f9（emulator_help p.10–11）。**未验证**——若要严格对齐需开模拟器数一次；本规格按 **6 键**设计、5 键可退化。

### 1.3 输入行与编辑（p.59–61）

- 模板键：常用算术表达式/向量/矩阵的预排版模板。
- 独立变量键：按当前 App 给 X/T/θ/N。
- comparison/Bool Palette 键、math/Greek Palette 键、°′″ 自动插入键。
- Backspace 删左字符（输入表单里回到默认值）；Delete 删右字符；**Clear 清屏含历史**（设置页则全部复位）。
- 光标键移动；到菜单/屏幕末端可用 Home/End 键（rockwheel 对角也支持）。
- 字符目录：方向键选字符 + Enter 输入；多页、可跳 Unicode block、可翻页甩动。

### 1.4 像素比例（重要：手册没给像素数）

手册只确认 **320×240 彩屏**（p.57「LCD and touchscreen: 320 × 240 pixels」）。各区像素高度**未验证**，以下为按 Prime 实机截图惯例的推断值，落地前用模拟器/照片核对：

| 区 | 高度（推断） | 依据 |
|---|---|---|
| 标题条 | 16–20 px | 一行小字 + annunciator 的常规高度 |
| 历史区 | ≈168 px（240−16−28−20−8） | 见下 |
| 输入行 | 24–28 px | 一行 textbook 字 + 光标 |
| 软键行 | 20–24 px | 按钮带圆角与标签 |
| 提示/坐标行 | 8 px | Plot 视图坐标显示 |

本项目不需要像素级对齐（屏是 240×320 竖屏），只需**结构比例**：标题 ≈6%、软键 ≈8%、输入行 ≈11%、历史 ≈70%。

---

## 2. 两种朝向的布局方案（lead 要求：横竖都要，给取舍）

### 2.1 横屏 320×240（与 Prime 像素级对齐）

    0 ┌────────────────────────────────────────────────┐
      │ CAS  π                        12:34 ▮▮▮▮▯▯▯▯ │ 标题条 16 px
   16 ├────────────────────────────────────────────────┤
      │ In[3] expand((x+1)^3)                          │
      │ expand(x³ + 3 x² + 3 x + 1)                    │ 历史 168 px
      │ In[2] 2^1000                                   │ （像素级滚动）
      │ …                                              │
  184 ├────────────────────────────────────────────────┤
      │ expand((x+1)^3▮                                │ 输入行 28 px
  212 ├────────────────────────────────────────────────┤
      │ Edit   Ans   View   Setup   Clear   Copy       │ 软键 20 px
  232 ├────────────────────────────────────────────────┤
      │ ↑↓ history · ENTER edit · ESC clear            │ 提示 8 px
      └────────────────────────────────────────────────┘ 240

- 6 个软键 × ≈53 px，与 Prime 按键宽度同量级；标签在上、按键在下（Prime 的 label-over-key 惯例）。
- 优点：与 Prime 截图可逐像素对照；320 宽让 26 列正文 + 右侧坐标条同时成立。
- 代价：历史区只剩 168 px（竖屏 234），长矩阵要 VIEW 全屏更多次；本项目**屏幕是竖屏，此方案仅作为参考基准**，不实现。

### 2.2 竖屏 240×320（本项目实际采用的结构，见 §9 提案）

标题 18 / 历史 234 / 输入 36 / 软键 18 / 提示 14。取舍：软键 5 个（240 宽放 6 个则每键 40 px，标签挤）；历史区最大化；输入行 36 px 可两行 9×18 正文（横屏 28 px 只能一行）。

---

## 3. App 模型（手册 ch.6，p.112–118，全部文字核实）

### 3.1 内置 18 个 App（p.112 表，按字母序）

| App | Symbolic | Plot | Numeric |
|---|---|---|---|
| Advanced Graphing | ≤10 个开句 | 画开句 | 数值表 |
| DataStreamer | —（外部传感器，手册不覆盖） | — | — |
| Explorer | 选函数族 | 画 | — |
| Finance | 选方法（TVM/现金流/债券） | 有就画 | 填值求解 |
| Function | ≤10 个 y=f(x) | 画 | 表 |
| Graph 3D | ≤10 个 z=f(x,y) | 3D 画 | x/y/z 表 |
| Geometry | 符号定义 | 画几何 | 计算 |
| Inference | 选检验/置信区间 | 检验结果图 | 填统计量 |
| Linear Solver | — | — | 填系数 |
| Parametric | ≤10 对 x(t),y(t) | 画 | 表 |
| Polar | ≤10 个 r=f(θ) | 画 | 表 |
| Sequence | ≤10 个序列 | 画 | 表 |
| Solve | ≤10 个方程 | 画单个函数 | 填值求解 |
| Spreadsheet | — | — | **主视图**（表格） |
| Statistics 1Var/2Var | ≤5 项分析 | 画 | 录入数据 |
| Triangle Solver | — | — | 填已知求未知 |

（用户提到的 Notes / Info 在真机 App Library 里有，但**不在本手册的 18 个之内**——手册只按字母序列了上表；标"未验证"。）

### 3.2 视图与切换键（p.115–118）

- 大多数 App 有三大视图 **Symbolic / Plot / Numeric**，由键盘左上的一组键切换；每个主视图配一个 **Setup 视图**（Symbolic Setup / Plot Setup / Numeric Setup），由各自的 Setup 键进。
- Setup 视图可覆盖系统级设置，**只对当前 App 生效**（p.77）；Symbolic Setup 各 App 完全相同（角度/数字格式/复数），Plot Setup 三页（范围/步长/绘图方式），Numeric Setup 定步长与 zoom。
- 不是每个 App 都有六个视图：Spreadsheet 无 Plot/Plot Setup；Explorer 只有 Plot。
- 典型流程（Polar 示例，p.119–122）：进 App 默认开 Symbolic → Setup 选弧度 → Plot 看图 → Plot Setup 改 θ 范围 → Numeric 看表 → Numeric Setup 改步长。
- App 数据自动保存；离开再回来数据还在；App Library 按最近使用排序，可按字母/固定序；App 可 Reset/复制/发送。

### 3.3 移植映射（本项目现状 → Prime 规范）

| Prime 概念 | 本项目 | 差距 |
|---|---|---|
| App Library（MENU 键） | HOME 四卡片（CAS/PLOT/FILES/SCRIPT） | 结构可保留；建议卡片加图标色块 + 副标题 ≤29 字符（已踩过坑 47） |
| Symbolic 视图（定义列表） | PLOT 屏 FUNC/POLAR/PARAM 三模式单表达式 | 差距大：Prime 是 10 个定义槽 + 勾选；建议第一阶段保持单槽，把"槽"概念留接口 |
| Plot 视图 | PLOT 屏（150 点采样、状态栏百分比、自动定窗） | 已有；缺 Zoom 菜单（In/Out/X/Y/Square/Decimal/Trig/Autoscale）、Trace、Goto |
| Numeric 视图 | 无 | 不做（表格与 CAS 引擎重复；低优先级） |
| Setup 视图 | 无独立屏；F5 切 DEG/RAD | 建议把 F5 扩成 Setup 菜单（角度/格式/步长） |
| Check（重算依赖） | 空行 ENTER 重算上一条（已有） | 一致 |

---

## 4. 键盘（G2；手册 p.57–61 编号图，文字核实）

键盘 17 个编号部件：

1. LCD 320×240 触屏 2. 上下文触摸菜单 3. **HP Apps 键**（视图切换组）4. Home 视图与首选项键 5. 常用数学/科学函数 6. Alpha 与 Shift 键 7. On/Cancel/Off 8. 目录键（List/Matrix/Program/Note）9. **Ans** 10. **Enter** 11. Backspace/Delete 12. **Menu（Paste）** 13. **CAS（CAS 首选项）** 14. **View（Copy）** 15. **Escape（Clear）** 16. **Help** 17. Rocker wheel（光标移动，对角也支持）

视图切换键就是"HP Apps keys"（p.64「accessed through the , , and keys near the top left of the keyboard」）——即 **Symb / Plot / Num** 三个键 + 各自的 **Setup** 键（p.115「accessed by pressing , , and 」）。CAS 键在键盘左侧。Help 键打开在线帮助（手册 ch.15）。

### 4.1 Shift / Alpha 状态机（p.60–61 表，Home 与 CAS 行为**相反**）

| 组合 | Home 效果 | CAS 效果 |
|---|---|---|
| Shift + 键 | 蓝色功能（二行功能） | 同 |
| Alpha + 键 | 橙色字符，大写 | 小写 |
| Alpha-Shift + 键 | 小写 | 大写 |
| 双击 Alpha | 锁定大写/小写直到复位 | 锁小写/大写 |

修饰键状态在标题条用 annunciator 显示（S=青、A...Z/a...z=橙、U=黄）。**本项目没有 Shift/Alpha 物理键**（5×8 虚拟键盘 40 键已定稿，实体 6×8 矩阵未焊），这套状态机**不移植**；但"修饰键 → annunciator → 一次性消耗"的模式本身值得留作以后加模板键时的范式。

### 4.2 与本项目 5×8 键盘对照（sim/sim_win32.c 的 s_keypad）

| Prime 部件 | 本项目键 | 结论 |
|---|---|---|
| Enter / Clear(Esc) / Backspace | ENT / AC / DEL | 保留 |
| Ans | ANS | 保留（Prime：全精度取 last） |
| View（Copy） | VIEW | 保留（Prime：全屏 + 滚动） |
| Menu（Paste）/ Apps | MENU | 保留（Prime：clipboard + App Library） |
| Help | 无 | 不做（引擎错误即帮助） |
| Symb/Plot/Num/Setup | 无 | 用软键栏承担（见 §9） |
| Rocker wheel | UP/DN/LEFT/RIGHT | 保留（LEFT/RIGHT 在历史里是平移 16 px，与 Prime 光标语义不同但已验证好用） |

---

## 5. 交互细节（全部文字核实）

### 5.1 历史

- 三套历史：CAS 一套 + Home 两套（代数/Textbook 一套、RPN 一套=栈，带栈层号）。**本项目只有一套 CAS 历史**——与 CAS 视图一致，不需要第二套。
- 非 RPN 历史按时间序：最老在上、最新在下（本项目同）。
- 取回表达式：双击它，或方向键选中后按 copy/Enter → 到输入行**继续编辑（不求值）**。
- 取回**结果**：选中后按 Enter → 到输入行。
- 不在屏上的条目：反复按方向键逐条步进，或甩动滚动；Home/End 直跳最老/最新。
- **剪贴板**：最近四条表达式常驻（MENU 键调出），清历史也不丢；只有表达式没有结果。
- Ans 键：取上一次答案（全精度）；**空输入行按二元运算符自动补 Ans**（本项目已实现"空行按 + * / ^ 插 last"，且已正确排除 `-`——见 docs/05 §3.1）。
- 空输入行按 Enter = **重算上一条**（本项目已实现）。

### 5.2 选中与复制粘贴

- 选中模型：先选中再操作（本项目 UP/DN 选中、整行浅蓝底 COL_BAR、自动滚到可见——一致）。
- 复制：选中项按 copy → 进剪贴板；粘贴到当前光标处；跨 App/编辑器通用（列表/矩阵/表格矩形选择）。
- 本项目无剪贴板：F4 历史列表 + ENTER 取回已覆盖 90% 场景；**建议**：把"最近 4 条表达式"做成 MENU 子菜单（低成本，Prime 同款）。

### 5.3 ESC 分层取消（Prime 的 Escape=Clear 键语义）

- 菜单开着 → 关菜单不选择；
- 输入行非空 → 清输入行；
- 计算进行中 → 取消当前操作（Prime 的 On/Cancel 键；本项目 ESC 忙时取消、闲时清行——一致）；
- 选中历史项 → 取消选中（本项目已实现）。

### 5.4 菜单行为（p.67–68）

- 两种选择法：直接触摸；或方向键高亮 + Enter。
- 快捷键：菜单顶端按某键直跳末项；底端跳首项；两键直跳底/顶；**输入条目名前几个字符直跳**；**输入条目编号直跳**。
- 选中即自动关菜单；不选关闭按 Esc/Cancel。
- Toolbox 菜单（Math/CAS/Catlg）400+ 函数；输入表单=对话框：数据字段直接输；菜单字段点两次开选项；开关字段点两次切换；Backspace 单字段复位、Clear 全部复位。
- **软键高亮**：本项目 F1–F5 高亮 160 ms 已实现（docs/05 2026-12-12 条目），保留。

### 5.5 错误与忙碌

- **错误样式（手册 p.51）**：错误信息**带引号**，如 "Syntax Error"。本项目引擎输出 Stop: xxx，红字一行（COL_ERR 0xD924），已修"错误行压住下一条 In[n]"（坑 52）。建议文案保持 Stop:，但可在提示栏补一行 Prime 式引号错误码的映射表（低优先级）。
- **忙碌指示**：手册无 hourglass/progress 文字（**未验证**，Prime 用标题条转圈 + 底部进度；本项目绘图已用状态栏百分比，CAS 长任务建议标题条右侧加转圈——calc_ui.c 已有 spinner 绘制路径 976 行，颜色 0xFFE0）。

---

## 6. 配色与排版

### 6.1 Prime 的颜色系统（手册 p.54–55、p.72）

- **annunciator 色**：柠檬绿（角度）、青（Shift）、橙（Alpha）、黄（用户键盘）、绿底灰边（电池）、白（CAS 字样）。
- **Color Theme（p.72）**：Light = 黑字浅底；Dark = 白字深底；右侧可选高亮色（shading，即选中条颜色）。
- **键面三色印刷**：白=主功能、蓝=Shift 功能、橙=Alpha 字符。
- **字号**：Home Settings 里 small/medium/large 三档（p.71）。
- 排版：输入行用 nonproportional（等宽）字体（p.51）；Textbook Display 开时结果按教科书二维排版，关时一维代数式（[[4,5],[6,2]]）。
- 图标风格：App Library 图标网格 + 触摸；Plot 里选中对象变浅蓝、当前变换深蓝三角（p.92–93 Geometry）。

### 6.2 给 240×320 屏的具体色值（RGB565，代码里已有的保留）

| 用途 | RGB565 | 说明 | 来源 |
|---|---|---|---|
| 工作区底 | 0xFFFF | #FFFFFF 纯白 | 已有 COL_BG（Prime Light 主题） |
| 正文 | 0x1947 | 近黑 | 已有 COL_TEXT |
| 弱化文字 | 0x9517 | 灰 | 已有 COL_DIM |
| 强调/表达式 | 0x231D | 深蓝 | 已有 COL_ACC |
| 错误 | 0xD924 | 红 | 已有 COL_ERR |
| 选中条 | 0xE75E | 浅蓝 | 已有 COL_BAR（Prime 的 shading） |
| 标题条 | 0x2AD6 | #2C5BB4 | 已有 COL_TITLE（Prime 标题条蓝） |
| 历史分隔线 | 0xDEDB | 浅灰 | 已有 COL_SEP |
| 软键面 | 0xEF5E | #E8EBF0 | 已有 COL_MENU |
| 软键边框 | 0xBE19 | #B9C0CC | 已有 COL_MENUB |
| **新增**：角度 annunciator | 0x7FE0 | #00E676 柠檬绿 | Prime 官方色（"lime green"） |
| **新增**：修饰键提示（备用） | 0x07FF / 0xFD8? | 青 / 橙 #FFA500 | 本项目无修饰键，仅备用 |

（标题条 #2C5BB4 已按 Prime 截图校准过；注意坑 38 的 ST7789 字节序 data_endian = LITTLE。）

### 6.3 字号层级（本项目已实现，与 Prime small/medium/large 对应）

| 层级 | 点阵 | advance | 用途 | Prime 对应 |
|---|---|---|---|---|
| body | 9×18 | 9 | 结果、输入 | medium |
| small | 6×11 | 6 | 上标、分母、序号、软键标签 | small |
| tiny | 4×10 | 4 | 分式里套分式 | — |

---

## 7. 与现有界面的对照（读的是 docs/05-ui-sim.md、docs/07-apps.md、sim/calc_ui.h、sim/sim_win32.c）

### 7.1 保留（已符合 Prime 规范，不要动）

1. 四区顺序：标题条 → 历史 → 输入行 → 软键（calc_ui.h：UI_STATUS_H 18 / UI_TAPE_Y 18 / UI_INPUT_Y 252 / UI_SOFT_Y 288 / UI_HINT_Y 306）——与 Prime 同构。
2. 输入行紧贴软键、结果向上生长。
3. 选中模型（UP/DN 选、ENTER 取回、LEFT/RIGHT 平移 16 px、ESC 分层、VIEW 全屏）。
4. 空行 ENTER 重算；空行 + 二元运算符自动插 last（- 除外）。
5. F1–F5 软键高亮 160 ms；F4 历史列表；F5 DEG/RAD。
6. 等宽字三档 + 灰度抗锯齿（4 bit 覆盖度 + gamma 0.62）——比 Prime 的位图字体更锐，240 px 窄屏上字形可读性优先，保留。
7. 短结果同行右对齐（HP 的 "6*6 → 36" 式）。
8. HOME 卡片式 App Library（MENU 进、ESC 回）。

### 7.2 要改（按优先级）

| # | 现状 | Prime 规范 | 改成什么 | 落点 |
|---|---|---|---|---|
| 1 | 标题条只有 CAS + RAD/DEG + 时钟 | 右侧时间+电池+annunciator，CAS 在左 | 左侧 CAS 白字；右侧时钟后加柠檬绿角度 annunciator（°/π 字形） | calc_ui.c draw_status() |
| 2 | 软键栏 5 键固定文案 CLR/DEL/ANS/HIST/DEG-RAD | 命令按钮动词化 | Edit / Ans / View / Setup / Clear（Setup 进小菜单：DEG-RAD、数字格式、步长） | UI_SOFT_Y 区 |
| 3 | 无剪贴板 | 最近 4 条表达式常驻 MENU | MENU（KEY_APPS）子菜单加 Clipboard 项；实现 4 槽环形缓冲 | ui_key() KEY_APPS 分支 |
| 4 | 错误文案 Stop: xxx | 引号错误码 | 提示栏加一行映射（如 "Syntax Error"↔syntax），正文保持 Stop: | result_text() |
| 5 | 绘图无 Zoom/Trace/Goto | Plot 视图按钮组 | PLOT 屏软键栏换 Zoom（In/Out/Square/Decimal/Autoscale）+ Trace + Goto | ui_plot.c |
| 6 | Setup 无独立屏 | 每主视图配 Setup | 把 #2 的 Setup 菜单做成覆盖层（输入表单式：字段+OK） | 新 ui_setup.c（低优先级） |
| 7 | 忙碌指示只有绘图百分比 | 标题条转圈 | CAS 长任务时标题条右侧 spinner（已有绘制路径） | draw_status() |

### 7.3 不做（明确排除）

- Shift/Alpha 修饰键状态机（无物理键；5×8 键盘已定稿）。
- RPN/Textbook 双历史（一套 CAS 历史够用）。
- 电池 annunciator（无电池；USB 供电可留"充电中"位）。
- Numeric 视图表格（与 CAS 重复）。
- 触摸手势（屏无触摸）。

---

## 8. 状态机规格（可直接实现）

### 8.1 软键栏状态

    state: idle ──F1..F5──> highlight(160ms) ──> execute(label)
    execute: Edit=取回选中表达式到输入行（不求值）
             Ans=插入 last（全精度）
             View=全屏查看选中结果（方向键 16px 平移，HOME 回原点，任意键退出）
             Setup=打开 Setup 覆盖层（DEG/RAD · 格式 · 步长）
             Clear=清输入行+历史（Prime Clear 语义）

### 8.2 ESC 分层（保持现状，写成规范）

    ESC: menu_open? → close_menu
        busy?      → cancel_engine
        selected?  → deselect
        input非空? → clear_input
        否则       → no-op

### 8.3 标题条渲染顺序（新规范）

    x=5   "CAS"            白字 small
    x=31  ° or π           柠檬绿 0x7FE0（角度 annunciator）
    右侧  HH:MM             白字 small（ui_clock_text，0=无时钟则省略）
          转圈 spinner     忙碌时（0xFFE0）

---

## 9. 240×320 竖屏上的 Prime 式布局提案

    0 ┌────────────────────────────┐
      │ CAS °              12:34 ◔│ 标题条 18 px（蓝 0x2AD6 白字）
 18 ├────────────────────────────┤
      │ In[3] expand((x+1)^3)      │
      │ expand(x³ + 3 x² + 3 x + 1)│ 走纸区 234 px（白底，
      │ In[2] 2^1000               │ 条目间 1px 灰线 0xDEDB，
      │ …（6 条，像素级滚动+滚动条）│ 选中条浅蓝 0xE75E）
      │                            │
 250├────────────────────────────┤
      │ expand((x+1)^3▮            │ 输入行 36 px（两行 9×18，
      │ …续行                      │ 光标 2px 竖条 450ms 闪）
 252├────────────────────────────┤
      │ Edit  Ans  View  Setup Clear│ 软键栏 18 px（5 键，
 288├────────────────────────────┤ 灰面 0xEF5E 蓝边 0xBE19，
      │ ↑↓ history · ENTER edit ·  │ 高亮 160 ms；Setup 弹
 306├────────────────────────────┤ 小菜单覆盖层
      │ ESC clear · F5 deg         │ 提示栏 14 px（COL_DIM）
 320└────────────────────────────┘

像素账：18 + 234 + 36 + 18 + 14 = 320 ✓（与 calc_ui.h 现值一致，即**本提案 = 现状 + §7.2 的六处增量**，不需要重排）。

软键栏细分（240 px / 5 键）：每键 46 px 宽、2 px 间隔、左右各留 5 px；标签 small 字居中偏上，按键提示（PC 键盘 F1–F5）在标签下一行 tiny 字。

Setup 覆盖层（Setup 软键触发，覆盖输入行以上）：

    0 ┌────────────────────────────┐
      │ Setup                 ✕   │ 18 px 蓝条
 18 ├────────────────────────────┤
      │ Angle     Radians ●       │ 字段行 22 px（标签 small，
      │           Degrees  ○      │ 值 body，选中柠檬绿）
      │ Format    Standard ●      │
      │           Fixed 2 ○       │
      │ Step      1       [edit]  │
      │                           │
      │            [ OK ]         │ 确认键 36 px
      └────────────────────────────┘

字段规则照 Prime 输入表单（p.68）：数据字段直接输；菜单字段点两次开选项；开关字段点两次切换；Backspace 单字段复位；ESC 或 ✕ 整层取消。

---

## 10. 未验证清单（文字资料拿不到，需模拟器/真机确认）

1. Prime 各区的**精确像素高度**（§1.4 全部为推断值）。
2. 软键行**按钮个数**（本文按 6 设计；模拟器 emulator_help 只证明 f1–f9 有键位映射）。
3. 忙碌指示的确切形式（转圈/沙漏/进度条）——手册无文字。
4. Notes / Info 是否算内置 App（不在本手册 18 个列表内）。
5. 柠檬绿/青/橙的准确 RGB（手册只给颜色名）。
6. G1 与 G2 的 UI 层差异（两边手册共用 G2 图文；Lefony README 明说 Prime G1 不是其目标，PrimeU2 支持 V1/V2/G1；**未验证**两者 UI 差异）。