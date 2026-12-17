# 05 · 界面：从表达式图排版，而不是贴字符网格

> 2.8 寸 240×320 竖屏 ST7789（SPI，8 线：GND VCC SCL SDA RES DC CS BLK，无触摸）。
> 本文记录 2026-12-11 的第二次设计：**放弃 fmt.c 的字符网格显示，改为遍历表达式图重新排版**。
> docs/03-ui.md 只保留硬件（接线、SPI 时序、背光）部分。

---

## 1. 为什么推翻第一版

第一版直接把引擎 fmt.c 输出的二维字符网格贴到屏幕上（30×20 个 8×16 格）。实测：

- expand((x-1)^10) 的网格是 **87 列**，屏宽只有 26 列 → 只能平移，用户看到的是被切碎的一段；
- 更致命的是**上标行与底数行被切开**：x^10 的 10 在上一行、x 在下一行，看起来就是"幂错乱"
  （用户 2026-12-11 反馈的正是这个）；
- 折行也不行：带框线的二维排版一折就散架。

结论：**字符网格是给打印机/宽终端用的，不是给 240 px 屏用的**。屏幕必须自己排版。

---

## 2. 排版器（firmware/components/cas_port/cas_render.c）

输入是一个**求值后**的 atom 图（cas_last_result() 取 LAST 绑定），输出是一串**像素操作**：

    typedef struct {
        int16_t x, y, w, h;   // y 以基线为 0，向上为负
        uint16_t cp;          // 字形码点
        uint8_t kind;         // GLYPH / RULE / PAREN_L,R / BRACK_L,R
        uint8_t size;         // 0 = body(9×18)  1 = small(6×11)
    } cr_op;

    typedef struct { cr_op *ops; int n, w, h; } cr_scene;   // w×h 是包围盒

    int cas_render(struct atom *p, int max_w, cr_scene *sc, cr_op *ops, int cap);

### 2.1 盒子构造

每个子表达式先做成一个 **box**（op 数组里的一段 + 自己的 w/asc/desc）：

| 构造 | 规则 |
|---|---|
| 文本 | 等宽字模，每格 advance 9（body）/ 6（small） |
| 幂 x^e | 指数换 small，基线上抬 dy = -(BODY_ASC-SMALL_ASC)-1 = -6 |
| 分式 a/b | 分子、1 px 横线、分母三段；分子下沉 2 px、分母上抬 3 px |
| 括号 | 按内容高度画**半个椭圆**；方括号画竖线 + 上下横 |
| 矩阵 | 2D 网格，**同一行共用一个基线**，列宽 = 每列最宽 + 8 px，外面套方括号 |
| 乘积 | 因子间 3 px 空隙；含负幂时转成分式（2 x^-1 → 2/x） |
| 希腊字母 | 符号名按子串映射（theta→θ、pi→π、hbar→ℏ），与 fmt.c 的 symbol_name_tab 同规则 |

### 2.2 断行（关键）

排版器把表达式展开成一串 **item**（box + 是否可断行 + 前导空隙），再贪心填充：

- 断点只在 **± 号之前**、**调用参数的逗号之后**、**右括号之前**；
- 断行前**看一个 item**，保证符号不会和它的项分家（+ 210 x^6 整块换行）；
- 续行缩进 12 px；
- 单个超长数字/字符串（如 2^1000 的 302 位）按整格切块，每块可断行。

实测：expand((x-1)^10) 在 228 px 宽下排成 4 行 197×84，2^1000 排成 12 行 237×270。

---

## 3. 屏幕布局（像素）

顺序照 HP Prime 手册（p.54/77）：**历史在上、输入行在下并紧贴按键**，菜单/软键最底。

| 区域 | y 范围 | 内容 |
|---|---|---|
| 标题条 | 0–17 | HP 式蓝底白字：CAS、RAD/DEG；右侧时钟 HH:MM（ui_clock_text()）和转圈/耗时 |
| 走纸区 | 18–251 | 历史条目，从下往上堆；像素级滚动 + 右侧细滚动条 |
| 输入区 | 252–287 | 提示符 + 表达式，按像素宽度折成 2 行，光标为 2 px 竖条（450 ms 闪烁） |
| 软键栏 | 288–305 | CLR、DEL、ANS、HIST、DEG/RAD（F1–F5） |
| 提示栏 | 306–319 | 随状态变：UP/DN history · F4 list · F5 deg / ENTER edit · LR pan · ESC clear |

每条历史：

    In[3] expand((x+1)^3)        ← 序号（dim）+ 表达式（accent，small）
    expand(x³ + 3 x² + 3 x + 1)  ← 排版结果（body，黑色）；错误为红色一行

- **短结果与表达式同一行**，右对齐，像 HP 的 "6*6 → 36"：结果只有一行、宽 ≤ 72 px，
  且表达式宽 ≤ 150 px 才算短（entry_inline()）；分式、幂、矩阵一律另起一行。
- 走纸区保留 **6 条**（UI_HISTORY），每条最多 1536 个 op（UI_ENTRY_OPS，约 18 KB）。
- UP/DOWN 滚动 24 px；ESC 忙时取消、闲时清行；AC 清空一切。

### 3.1 交互（照 HP Prime 手册，摘录见 docs/ux/hp-prime-notes.md）

HP 的规则是"先选中、再操作"：光标键在历史里选条目，ENTER 把表达式取回输入行。

| 键 | 没有选中时 | 有选中时 |
|---|---|---|
| UP / DOWN | 选中最新条 / 更老一条（已在最新则不动） | 往老 / 往新移动，越到最新就取消选中 |
| ENTER | 提交输入行；**输入行为空时重算上一条**（HP 手册 p.78） | **取回该条的表达式**到输入行继续改（不提交） |
| LEFT / RIGHT | 移动输入光标 | 平移选中结果 16 px（宽到装不下的结果才需要） |
| HOME / END | 光标已到两端时选中最老 / 最新 | 直接跳到最老 / 最新 |
| ESC | 取消计算，否则清空输入行 | 取消选中 |
| 任意可打印字符 | 输入该字符 | 输入该字符，同时取消选中 |
| F4 | 开关历史列表 | 同左 |
| F5 | RAD ↔ DEG | 同左 |
| VIEW（F6） | 最新结果全屏查看 | 选中结果全屏查看 |

- 全屏查看（HP 的 View 键）：结果超出走纸区高度时用，整屏只剩标题条 + 结果，
  方向键按 16 px 平移（超宽超高的多项式、矩阵靠它看完），HOME 回到左上角，其它任意键退出。
- 空输入行按二元运算符（+ * / ^）会先插入 `last`，等价于 HP 的"接着上一个答案算"。
  **`-` 不在其列**：没有独立负号键时它必须还能当负号用（否则 `-3/2` 会变成 `last-3/2`）。

选中条目整行加浅蓝底（COL_BAR），并自动滚动到完全可见。

### 3.2 DEG / RAD

- 引擎侧接口：cas_angle_mode_set()/cas_angle_mode_get()（"CAS_ANGLE_RAD"/"CAS_ANGLE_DEG"），
  由 tools/patch_core.py 的 patch_angle_mode() 生成：eval_sin/cos/tan 在 DEG 下把已求值的
  参数乘 π/180；eval_arcsin/arccos/arctan 把结果乘 180/π。dsin/dcos/dtan 不用改，
  eval_derivative 先 evalf 再分派，拿到的已经是弧度。
- 实测（DEG）：sin(30)=1/2、cos(60)=1/2、tan(45)=1、asin(1/2)=30、atan(1)=45、
  d(sin(x),x)=(π/180)cos(x)。**限制**：defint 仍在弧度域积分，DEG 下
  defint(sin(x),x,0,pi/2) 得 1.14e-7 而不是 1。
- 界面用 F5 切换，状态栏显示 CAS RAD / CAS DEG。

外观照 HP Prime 参考机的屏幕：顶部蓝色标题条（#2C5BB4），白色工作区，历史行之间 1 px 灰线，
输入行下方 2 px 黑线，底部灰底蓝框菜单按钮。

### 3.3 显示规则（跟 fmt.c / HP Prime 对齐）

| 情形 | 显示 | 原因 |
|---|---|---|
| 指数 1/2、1/3、1/4、1/5 | 根号 + 上划线，n 次根带小号指数 | HP 用根号，不用 x^(1/n) |
| 分母是 1/2、1/3 次幂（如 5/√2） | 分母同样画根号 | 否则分母显示成 "2^(1/2)"，比分子还高 |
| 分式里再套除法（如 1/(1+1/x)） | 内层写成一行 a/b，外层才堆叠 | 层层堆叠会把块高翻倍，正是上游排版"庞大"的来源 |
| 分式里的和式（如 (x+1)/(x²-1)） | 分子分母各自一行 join | 分子里再堆一个分式会撑爆行高 |
| 指数 1/n（n > 5） | 仍是上标分式 | 字库只有一个 √ 字形 |
| 虚数单位 | i | fmt.c 用 isimaginaryunit() 判断，否则显示成 (-1)^(1/2) |
| 浮点 | 6 位有效数字 | 与 fmt.c 一致，矩阵不会被撑爆 |
| 1 维 / 2 维张量 | 列向量 / 矩阵（≤ 8×8） | nroots、eigenval 直接可读 |
| 求和里的负数项 | 只画一个减号 | 外层已经画了运算符 |

### 3.4 expand() 是真函数

上游 Eigenmath 没有 expand 这个符号（只有 noexpand，"展开"是 run() 里的全局开关）。
以前输入 expand(f) 会被当成未定义函数，输出外部包着 expand(<已展开的式子>) —— 那个壳是假的。
现在 patch_core 的 patch_expand() 在符号表里注册 EXPAND 关键词，实现放在生成的 main.c 里：
把 expanding 置 1 求值参数，再把开关还原。

### 3.5 函数名别名（ASIN/ACOS/ATAN）

引擎只有 arcsin/arccos/arctan，而 HP 键面写 ASIN/ACOS/ATAN。做法是给这 6 个短名
（含 asinh/acosh/atanh）在 defs.h 里各开一个符号表槽位、在 symbol.c 里指向同一个
eval_* 函数（patch_core.py 的 patch_aliases()）。
**不能**写成 init 脚本里的用户函数：实测 "asin(x) = arcsin(x)" 会算成 arcsin($ arg1)，
用户函数在参数求值前就展开了定义体。槽位取 bucket 0 的空位（BUCKETSIZE = 100，
0–9 已用），所以两个名字各自是一个独立 KSYM，打印出来也是各自的写法。

---

## 4. 字库（cas_font_data.h，tools/gen_font.py 生成）

| 用途 | 字体 | 点阵 | advance | ascent | descent |
|---|---|---|---|---|---|
| 正文（结果、输入） | DejaVu Sans Mono | 9×18 | 9 | 14 | 4 |
| 小字（上标、分母、序号、软键） | DejaVu Sans Mono | 6×11 | 6 | 9 | 2 |
| 极小（分式里再套分式） | DejaVu Sans Mono | 4×10 | 4 | 8 | 2 |

**灰度抗锯齿（4 bit 覆盖度）**：字形不再是 1 bpp，而是每像素 0–15 的墨量。

- GDI 以 **8 倍字号** NONANTIALIASED_QUALITY 渲染（笔画被 hint 到整 8 倍像素，粗细天然均匀），
  再用 PIL 的 BOX 滤波降采样到目标字号，得到真实的覆盖率。
- 打包时做两件事：① 每个字形按峰值归一化（scale = 15 / peak，peak ≤ 0.5 不放大），
  ② **gamma 0.62**（15 × (min(1, ink·scale/15) ^ 0.62)）。没有 gamma 时 1 px 竖笔只有
  约 0.5 覆盖度，整屏发灰；加了之后主干到 0xD–0xE，边缘停在 0x5–0x9，正是抗锯齿该有的样子。
- 存储：uint8_t rows[asc+desc][(adv+1)/2]，**每字节两个像素，高半字节=左像素**。152 KB，
  const 数组进 flash（不是 RAM）。
- 绘制：UI 层用 mix565() 把前景色按覆盖度混到背景上（px_alpha()），所以文字在蓝标题条、
  浅蓝选中条上都能正确过渡。tools/render_test.c 只按 a ≥ 8 二值化，它是排版检查器不是屏幕。
- 152 个码点：ASCII + 希腊字母 + 数学符号（× − ≤ ≥ ≠ ∞ √ ∑ ∫ ≈ ° 等）。
- 生成命令：python tools/gen_font.py（--font/--threshold/--out/--preview/--sample-file）。

---

## 5. 平台接口

sim/calc_ui.h 只有一个屏，平台必须提供：

    uint32_t ui_tick_now(void);                       // 毫秒时钟
    void ui_engine_submit(const char *expr);          // 入队，立即返回
    void ui_engine_cancel(void);                      // 中断正在跑的任务
    void ui_engine_set_angle(int deg);                // F5：切弧度/角度（引擎侧）
    void ui_engine_result(const cr_scene *sc, const cr_op *ops, int nops,
                          const char *text, uint32_t ms, int status);   // 仅 UI 线程调用

PC 实现（sim/sim_win32.c）：worker 线程跑 cas_run() → 成功后立刻
cas_render(cas_last_result(), LCD_W-12, ...)，结果槽加临界区，UI 线程 30 ms 轮询。
设备实现（待做）：worker 在 core 1 跑同样流程，结果通过队列交给 core 0 的 UI 任务，
esp_lcd_panel_draw_bitmap 刷脏行。

---

## 6. 构建与运行

    bash tools/build_sim.sh        # -> sim/build/calc_sim.exe（复用 host/build/obj/*.o）
    tools/run_sim.sh               # 按 mtime 增量重编后启动
    run_sim.bat                    # 双击启动（走 tools/run_sim.sh）

无头出图（回归用）：

    ./sim/build/calc_sim.exe --shot out.ppm --keys "expand((x-1)^10){ENTER}"

--keys 支持 {ENTER}{ESC}{UP}{DOWN}{LEFT}{RIGHT}{HOME}{END}{DEL}{AC}{F1}..{F5}，普通字符直接输入。

---

## 7. 移植清单（屏幕到货后）

1. esp_lcd 点亮 ST7789（240×320，SPI 40 MHz，BGR 顺序视模块而定）；
2. 帧缓存 150 KB 放 PSRAM（heap_caps_malloc(..., MALLOC_CAP_SPIRAM)），UI 任务只写它；
3. 全屏刷一次约 6 ms @40 MHz，之后只刷脏行（一次结果 ≤ 30 行）；
4. 物理键盘矩阵 → ui_key()，与仿真里的 5×8 虚拟键盘（40 键）一一对应；
5. 背光 BLK 接 PWM（LEDC），默认 70%；
6. 按键去抖在扫描任务里做，**不要放进 UI 绘制循环**。

## 8. 已知限制

- 历史只有 6 条（RAM：6×18 KB op 池）；不够就换 PSRAM 池。
- 单行宽 232 px；选中条目后 LEFT/RIGHT 平移 16 px，未选中时只能看到左端。
- 超过 8×8 或三维以上的张量不排版，显示 "matrix"（1 维按列向量显示，2 维按矩阵）。
- 浮点按 6 位有效数字显示（跟引擎 fmt.c 一致），虚数单位按 fmt.c 的规则显示成 i。
- DEG 下 defint 仍在弧度域积分（见 3.2）。
- `defint` 对 `(1-x^2)^(3/2)` / `^(5/2)` / `x^4*sqrt(1-x^2)` 单独形式报 `unsolved integral`（上游同样如此）；
  但 `x^2*(1-x^2)^(5/2)` 这类上游能算——曾因移植丢掉 `evalf()` 静默返回 0，见 AGENTS.md 坑 43。

## 9. 踩坑（写代码时踩到的）

0. **box 的 op 区间不能用 s_n - first 收尾**：box_join 原来把"从 first 到 arena 当前顶端"整段
   算成自己的区间。可是 box_quotient 先建整个分子、再建整个分母，分子的 first 早、分母的 op
   在它之后——分子盒子会把分母的 op 也圈进去，于是分母被 shift 两次，数字叠印在一起
   （(x+1)/(x^2-1) 显示成两个 (x²−1) 压在一起）。现在每个盒子记
   `end = max(part.first + part.count)`，只拥有自己那一段。判据：@expr 的 op dump 里
   某个 op 出现在它不该出现的 x 位置，就是区间被吞了。

1. **C 的实参求值顺序不确定**：box_frac(box_text(nb), box_text(db)) 里 gcc 先算后者，
   于是 op 区间 [num.first, den.first+count) 变成空，分式的横线永远画在 x=0。
   现在每个合成盒子取 imin(各部分 first) 到 s_n 作为自己的区间。
2. **只为量宽度而构造一次 box 会把 op 留在池里**，父盒子的区间覆盖它 → 数字被画两遍。
   现在先构造再复用，绝不构造两次。
3. **矩阵里每个格子必须共用一个行基线**（用行内最大 asc 定位），否则分式格会骑到上一行去。
4. **负号会被画两遍**：和式（box_add / flow_add）先推一个 "−" 再画项，而项里的
   `box_number()` 又会为负的有理数补一个减号。只有当乘积的首因子是 **−1** 时
   `box_product()` 才丢掉符号，首因子是 −2100 这种就漏了 → 屏幕上出现 "− −2100 x⁵"
   （用户报的就是这个：`sqrt((10-x)^7)`）。修法：给 `box_product` / `box_quotient` /
   `box_flat_div` / `box_inline` / `box_term` 都加一个 `sign_done` 参数，符号已由外层
   画出时首因子走 `box_abs_number()`。判据：op dump 里出现连续的 `cp=2212`。
5. **行首的一元负号要紧贴它的项**：`box_add` 原来对所有项用同一个 `CR_SIGN_GAP`，
   于是根号里读成 "√− x⁷"。现在首项是负数时先把 "−" 和项用 gap 0 拼成一个盒子，
   再接后面的 ± 项。
7. **右括号画成左括号**：`draw_bracket()` 里 `int xx = right ? x : x;` 三目算子两边同值，右括号竖线永远在左 → 向量/矩阵两个开括号。改成 `x + w - 2`，横杠仍跨整个盒宽。
6. **赋值语句会显示成上一条结果**：界面排版读 `cas_last_result()`（即 `LAST` 绑定），
   而上游 `eval_setq()` 规定返回 `NIL`、`run_buf()` 不给 `NIL` 写 `LAST` → `z = 1 - x^2 - y^2`
   屏上是前一条的值。修法：`patch_core.py` 的 `patch_setq_value()` 让赋值返回它自己的值，
   `run.c` 用 `running_init` 抑制初始化脚本的打印与 LAST 写入。
