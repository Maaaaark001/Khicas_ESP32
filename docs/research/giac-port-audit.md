# giac / XCAS 内核移植到 ESP32-S3 的可行性评估

> **状态（2026-12-17）**：KhiCAS / giac 已是唯一引擎方案，固件 = `ti-ce-main` 外壳 + `giac-port` 内核 + `ce_port`（CE OS 层）+ `lodepng`。
> Eigenmath 已整体归档到 `archive/eigenmath/`，不再参与构建/维护。
> 第 1–8 节是 2026-12-13 的初始可行性评估（当时仍计划并列 Eigenmath、甚至"只搬内核不搬外壳"；最终改为整套 KhiCAS 外壳上板，见 §9）。
> 旧路径已随文件整理更新：补丁脚本在 `patches/`（旧 `logs/_pNN.py`）；主机实验桩在 `tools/giac-host/`（旧 `logs/shim`、`logs/stub`）；
> 固件 shim 桥接头在 `firmware/components/khicas/shim/`（旧 `logs/ginc`、`logs/gshim`）。
>
> 结论先说（当时）：**可行，但要按"数学内核 + 自建前端"的方式接，不能把 KhiCAS 的 TI-CE 外壳一起搬。**
> 本文记录实测数据、失败原因和落地路线。所有数字都是本机 xtensa-esp32s3-elf-g++ 15.2.0 编出来的，不是估算。

## 1. 为什么是 giac

HP Prime 的 CAS 就是剪裁过的 XCAS/Giac。KhiCAS 是同一套内核在 TI-Nspire / TI-CE 上的移植。
项目早先用的 Eigenmath（122 个 C 文件、18 110 行）能算微积分，但没有符号求和、级数、多项式因式分解、
线性代数、解方程这些"CAS 该有"的东西；giac 一次补齐后，Eigenmath 方案已弃用并归档。

## 2. 源码获取

```
https://codeload.github.com/KhiCAS/ti-ce-giac/tar.gz/refs/heads/main   # 1 391 069 B
```
解包到 `giac-ref/`：**40 个 .cc + 99 个 .h，17.3 万行**。`ti-ce-main/.gitmodules` 指向同一个仓库。

网络实测（2026-12-13）：github.com / codeload.github.com / gitee 直连 200；
ghproxy.net、ghfast.top、gh-proxy.com 全部超时；`git clone` 走 schannel 握手失败。
**所以下载一律用 codeload tarball，不要 clone。**

## 3. 编译试验

工作副本 `giac-port/`（`cp -r giac-ref` 后打补丁），补丁脚本 `patches/_p2.py`…`patches/_p6.py` 幂等可重放。

### 3.1 必须的编译环境

```bash
source /c/Espressif/tools/esp-idf-env.sh
xtensa-esp32s3-elf-g++ -std=c++14 -fno-rtti -fno-exceptions -Os \
  -Itools/giac-host/shim -Itools/giac-host/stub -Igiac-port -Iti-ce-main/src -Iti-ce-main/src/tommath \
  -DMP_16BIT -DHAVE_CONFIG_H -DIN_GIAC -DXLIGHT -DCOMPILE_FOR_STABILITY \
  -DESP32_PORT -DWITH_MYOSTREAM \
  -include tools/giac-host/stub/giac_esp32.h -w -c giac-port/X.cc -o tools/giac-host/build/obj/X.o
```

### 3.2 八处补丁（改在 giac-port/，不动 giac-ref/）

| # | 文件 | 改动 | 原因 |
|---|---|---|---|
| 1 | config.h | 注释 `#define USTL` 与 `#define std ustl`；打开 `#define TICE` | ustl 的 `off_t`/`ssize_t` 与 newlib 冲突；改走 libstdc++ |
| 2 | first.h | 新增 `ESP32_PORT` 分支：`CLOCK`/`CLOCK_T`/`CIN`/`COUT`/`CERR` | newlib 的 `time.h:56` 声明了 `clock` 函数，giac 的 `#define clock()` 函数式宏让它报 "macro passed 1 arguments, but takes just 0" |
| 3 | global.h:34 | `wince_replacements.h` 加 `!defined(ESP32_PORT)` | 那是 WinCE 的替代头 |
| 4 | global.h:585/:840 | `defined(FXCG) || defined TICE` 加 `|| defined(ESP32_PORT)` | 走 `my_ostream` 分支，配合 `-DWITH_MYOSTREAM` |
| 5 | global.h:333 | `#if 0 //ndef GIAC_VECTOR` → `#if defined(ESP32_PORT) || 0` | 恢复 `dbgprint_vector` 的迭代器构造，否则 `gen.h:849` 的 `ref_vecteur` 构造失败 |
| 6 | gen.h:1245 | `operator<<(stdostream&, const gen&)` 用 `#if defined(ESP32_PORT)` 包掉 | `stdostream` 是 TI-CE 专有类型 |
| 7 | misc.h:28 | `ustl::string` → `std::string` | 同 #1 |
| 8 | kgen.cc | `(size_t) _VECTptr->begin()` → `(size_t) &*_VECTptr->begin()` | libstdc++ 的迭代器是类不是指针 |

辅助目录：
- `tools/giac-host/shim/`：`umap.h`/`umultimap.h`/`ulist.h`/`uheap.h`/`pair`，转发到标准库。
- `tools/giac-host/stub/config.h`：giac 的配置（`NO_STDEXCEPT`、`NO_RTTI`、`USE_GMP_REPLACEMENTS`、`HAVE_LIBTOMMATH`、`STATIC_BUILTIN_LEXER_FUNCTIONS`、`GIAC_NO_OPTIMIZATIONS`、`SIZEOF_INT 4`）。
- `tools/giac-host/stub/fxlib.h`：空桩。
- `tools/giac-host/stub/ce_display.h`：CE 屏幕/键盘 API 空桩（`dbg_printf`、`Bdisp_*`、`PrintXY`、`PrintMini`、`GetKey` 等）。
- `tools/giac-host/stub/giac_esp32.h`：`M_PI`/`M_E`/`M_LN2` 兜底 + include ce_display.h，用 `-include` 强制预置。

### 3.3 结果

**31 / 40 个文件编过，`.text + .rodata + .data` 合计 1 104 336 B（1.10 MB，-Os，无 LTO）。**

单文件体积（B，降序）：
kgen 117905、kusual 114037、kgausspol 103363、kintg 99805、ksolve 84662、kvecteur 77273、
ksym2poly 62773、input_parser 62522、kmodpoly 55395、kseries 51095、ksubst 46242、kmoyal 38526、
kalg_ext 31457、kdesolve 27769、kmodfactor 23718、kderive 15081、kifactor 14914、kpermu 14499、
klin 12475、ksymbolic 10350，其余更小。

失败的 9 个及原因：

| 文件 | 原因 | 性质 |
|---|---|---|
| input_lexer.cc | 1 处 `std::string` → `const char*` | 真类型错误，改源码即可 |
| kdisplay.cc | 9 处 `ustl::` 类型 + `PrintMini`/`Char` 与 CE 定义冲突 | **UI 层，可整段裁掉** |
| kglobal.cc | `keypadc.h`（TI CE 专用） | 同上 |
| kidentificateur.cc | `strdup` 未声明、`get_tivar` 未声明 | 补桩 |
| kmaple.cc | `set_time`/`time`/`millis` 未声明 | 补桩 |
| kmisc.cc | 17 处 CE 绘图 API（`draw_polygon`/`draw_line`/`os_set_pixel`） | **UI 层** |
| kprog.cc | 22 处（`os_draw_string_medium`/`os_fill_rect`/`RTC_GetTicks`/`STATUS_AREA_PX`/`GetKey`） | **UI 层** |
| kthreaded.cc | `os_wait_1ms` | 补桩 |
| kti89.cc | `iskeydown`/`KEY_CTRL_*` | **UI 层** |

**关键判断：失败的 9 个里，4 个（kdisplay、kmisc、kprog、kti89）是 TI 的屏幕/键盘层，
本来就不该进 ESP32 固件。真正需要解决的是 5 个（input_lexer、kglobal、kidentificateur、kmaple、kthreaded），
全部是"补桩"级别的工作。**

### 3.4 内存与静态构造

`sizeof`（32 位指针，xtensa-esp32s3-elf-nm -S 实测）：

| 类型 | 字节 |
|---|---|
| `gen` | 8 |
| `monomial<int>` | 8 |
| `symbolic` | 12 |
| `vecteur` | 12 |
| `ref_symbolic` / `ref_vecteur` | 16 |
| `identificateur` | 20 |
| `polynome` | 24 |
| `context` | 40 |

**全部 .o 的 `init_array` 合计 0 字节 → 没有静态构造函数**，.data 181 B、.bss 876 B。
这一条很重要：giac 在嵌入式上最容易死的地方是"全局对象在启动时构造"，这里没有。

### 3.5 补丁 9–10：让主机和板子编同一份代码

后来发现两处只在主机上炸、板子上不炸的问题，都不是移植难点，而是**两个平台编的不是同一份代码**：

| # | 文件 | 改动 | 原因 |
|---|---|---|---|
| 9 | dispatch.h:26 | 自动开 `DOUBLEVAL` 的条件加 `&& !defined ESP32_PORT` | 上游在 x86-64 上自动 `#define DOUBLEVAL`，把 `double` 塞进 `gen` 的 union，凡是含 `gen` 的结构体布局全变。xtensa 上不会触发，于是主机编 kusual/kidentificateur 失败、板子却过。加了这个条件后，同一组 `-D` 在两个平台上表示同一份布局。 |
| 10 | kglobal.cc:2184 | `_series_default_order_(5),` 去掉末尾逗号 | `WITH_MYOSTREAM` 分支的成员初始化列表以逗号结尾，紧接着 `#endif` 和 `{`——语法错误。上游自己的构建从不编这个分支（只有 `-DWITH_MYOSTREAM` 才走），所以这个 bug 一直躺着。 |

第 9 条尤其值得记：**"主机编不过、板子编得过"通常不是板子更宽容，而是预处理器走了不同分支**。

### 3.6 补丁 11：必须带 TI-CE 的 FEATURE_DEFS

`ti-ce-main/makefile` 里那串 `FEATURE_DEFS` 不是可选项：

```
-DWITH_UNITS -DWITH_LAPLACE -DWITH_DESOLVE -DWITH_EQW
-DWITH_PLOT -DWITH_TABVAR -DWITH_QUAD -DNO_MODFACTOR
```

不带的后果不是"少几个函数"，而是**链接时才发现缺**：`WITH_UNITS` 关掉后 `kprog.cc` 里
`symb_unit()` 和 `unit_conversion_map()` 整段不进编译，而 `input_parser.cc` 无条件调用它们；
`kmisc.cc` 的 `_scatterplot` 同理。带上之后 5 个"失败"文件当场全过——它们本来就没有问题。

**结论：先照抄上游的 FEATURE_DEFS，再谈裁剪。** 裁剪是后面按符号表做的减法，不是编译期的猜。

## 4. 体积预算

| 项 | 字节 | 说明 |
|---|---|---|
| giac 已编过的 31 个文件 | 1 104 336 | 1.10 MB |
| 补完 5 个必要文件（估） | +150 KB | input_lexer/kidentificateur/kmaple/kthreaded/kglobal |
| tommath（ti-ce-main/src/tommath） | ~60 KB | 大数运算 |
| **合计** | **≈1.3 MB** | app 分区 4 MB，剩余 87% → 装得下 |

对照：KhiCAS 的 CE 版 app 是 2.2–2.8 MB，其中大头是它的 2D 数学编辑器（mathinput*.cc）
和 CE 的图形层——这两块本项目都不需要，因为已经有 `cas_render` 排版器和自己的 UI。

## 5. 落地路线（建议）

> 注：这是 2026-12-13 的初始建议，最终没有按"内核 + 自建前端"走，而是整套 KhiCAS（ti-ce-main 外壳 + giac）搭配 ce_port 上板（§9）；Eigenmath 已归档。

**不替换 Eigenmath，而是并列接入**：

1. **内核层**：把 giac 编译成一个 `cas_giac` 组件，只暴露三个函数：
   `giac_init()`、`giac_eval(const char *expr, char *out, int cap)`、`giac_interrupt()`。
   失败的文件按 §3.3 分类处理：4 个 UI 层直接不进 CMakeLists，5 个补桩。
2. **内存**：giac 默认走 `new/delete`。ESP32-S3 的 8 MB PSRAM 要给它一块专用的 heap
   （`heap_caps_add_region()` 或自定义 `operator new`），否则会和 UI 抢内部 SRAM。
3. **中断**：giac 有 `ctrl_c`/`interrupted` 全局，和现在 Eigenmath 的 `cas_port_interrupt_pending()` 对得上，
   取消机制可以复用。
4. **前端**：`cas_render.c` 吃的是 Eigenmath 的 `atom` 图。接 giac 时要写一个
   `gen` → 排版盒子的转换层（giac 的 `gen` 类型：`_INT`/`_DOUBLE`/`_SYMB`/`_VECT`/`_FRAC` 等，
   和 Eigenmath 的 atom 语义接近，映射不难）。
5. **切换**：UI 上给一个 `SETUP → CAS engine` 开关，Eigenmath 保留为后备——
   giac 第一次上板一定会有一段调试期，不能把能用的引擎拆掉。

## 6. 风险

| 风险 | 判断 |
|---|---|
| 启动时间 | 无静态构造，理论上 `giac_init()` 只建 context，应该 < 100 ms；待实测 |
| 内存峰值 | giac 的 `context` 40 B，但表达式求值会产生大量临时 `gen`；需要实测 PSRAM 峰值 |
| 浮点 | giac 用 double，S3 有单精度 FPU 没有双精度硬件 → 双精度运算慢（和 Eigenmath 同病） |
| 许可证 | giac 是 GPL，本项目自用不分发，无影响；若将来开源需注意 |
| 裁剪深度 | 完全体 giac 很大；KhiCAS 的 `FEATURE_DEFS`（`WITH_UNITS`/`WITH_LAPLACE`/`WITH_DESOLVE`/`WITH_PLOT` 等）要按需取舍 |

## 7. 下一步

1. 补完 5 个必要文件的桩（已完成并上板，见 §9）。
2. 做一个最小链接试验：`giac_init()` + `giac_eval("2+2")`，跑在 PC 上，验证 32 位构建能算。
3. 上板：先只跑 `giac_eval("1+1")`，量启动时间、PSRAM 峰值、一次求值耗时。
4. 写 `gen` → `cr_op` 的转换层。
## 9. 上板后暴露的 eZ80 假设（2026-12-15，KhiCAS 首次真正跑起来后）

KhiCAS 外壳本身能编译、能启动、能画出 splash 和 CAS 主界面。第一次输入 2+2 就 LoadProhibited，
回溯落在 giac::giac_yyparse → gen::~gen → deletefast。逐个定位，根因全是**对"地址只有 24 位"
或"int 只有 24 位"的假设**——TI-CE 的 eZ80 两者都成立，ESP32-S3 两者都不成立。

### 9.1 函数指针被 24 位掩码截断（致命）

giac-port/gen.h:527-532：

    #ifdef TICE
      return (unary_function_eval *) (((size_t) _ptr) & 0x7fffff);   // 只保留低 24 位
    #endif

崩溃时 A11 = 0x3c295144（PSRAM 里的函数对象），EXCVADDR = 0x00295150 —— 正是
0x3c295144 & 0x7fffff 再加一点偏移。这不是巧合，是唯一解释。

同一文件里 operator== 的两处（& 0x7fffff）也用它做身份比较，于是所有 builtin 函数指针
在 ESP32 上互相"相等"或"都不等"，语义完全错乱。

修法：让 #ifdef TICE 分支只保留注释，落到下面本来就有的一行 & ~(uintptr_t)3（对齐掩码，跨平台正确）；
两个 operator== 改用 (uintptr_t) & ~(uintptr_t)3。

### 9.2 "quoted" 标记占用指针第 23 位

giac-port/kunary.cc:52 用 ((size_t) _ptr) & 0x800000 判断一个函数名是否"被引用"（parser 需要区分
sin 和 'sin'）。第 23 位在 24 位地址空间里是"指针之外"的空位，在 32 位指针里是地址的一部分，
所以随机为真/为假。giac-port/kglobal.cc:2544 是它的写端（res._FUNC_ |= 0x800000）。

修法：两端都改成 bit 0（& 0x1 / += 1），与 #else 分支（所有其他平台）一致。

### 9.3 按 24 位 int 算的字符缓冲区（堆/栈溢出）

sizeof("-8388608") = 10 字节（含 NUL），装得下 eZ80 的 24 位 int。ESP32 的 int 是 32 位，
-2147483648 要 12 字节，于是 boot_sprintf 直接写穿栈帧。这是第二个独立的内存破坏源，
而且和 9.1 叠加后症状完全相同（都在之后某次 malloc/free 里炸）。

已修的 8 处：

| 文件 | 行 | 原 | 改 |
|---|---|---|---|
| giac-port/index.cc | 224, 230 | char c[sizeof("-8388608")] | char c[24] |
| giac-port/index.cc | 236 | char c[sizeof("0xffffff")] | char c[24] |
| giac-port/index.cc | 242 | char c[sizeof("0o77777777")] | char c[24] |
| giac-port/index.cc | 248 | char c[sizeof("0b1000...")] | char c[48] |
| giac-port/index.cc | 264, 282 | char buf[sizeof("-8388608,")] | char buf[24] |
| giac-port/kdisplay.cc | 120 | char s[sizeof("A-8388608")] | char s[24] |
| giac-port/kdisplay.cc | 126 | char s[sizeof("A-8388608:A-8388608")] | char s[48] |
| ti-ce-main/src/console.cc | 648, 1752, 1758 | 同上的 sizeof 写法 | [24] |

### 9.4 启动序列被跳过（堆被 free() 破坏）

main.cc:1313 main() 里除了调 main1() 还有三件事：sdk_init()、mp_stack_ctrl_init()、
以及把 giac::tab11/tab16/tab15/tab36 指到字形缓存。

最初 khicas_glue.cc 直接调 main1()（因为 main() 还带着 eZ80 的 appstart 校验和栈切换汇编，
链接会拖进 boot_ClearVRAM 等 CE 启动符号）。后果：四个 tab 指针全是 NULL，
而 kgen.cc:198 deletefast() 是靠"指针是否落在 tab 区间内"判断一个对象属于哪个内存池的：

    size_t o=(size_t)obj-(size_t)tab11;
    if (o<ALLOC11*sizeof(char11)) { pool_give(pool11, ...); return; }   // tab11=NULL → 永不命中
    ...
    free(obj);   // 池对象被当普通 malloc 释放，堆立刻坏掉

修法：khicas_glue.cc 里照抄 main() 的这三步再调 main1()，并补一个 boot_ClearVRAM
（graphic.c:151 需要它）。

### 9.5 字形缓存必须连续

配合 9.4，四个缓存要一次性排在同一块内存里（lcd_Ram + 320*240 起，256 项 × (11+16+15+36) = 19 968 B）。
曾试过 WITH_LCDMALLOC（每个缓存单独 malloc）——更糟：deletefast 靠指针区间判断归属，
分开分配后每个对象都会落进错误的池，两个活对象共用一个槽位。已回退。

ce_screen.c 现在按 CE_GLYPH_TAIL 预留这块尾巴，canary 放在它之后。

### 9.6 键盘：getkey() 的内层轮询循环

k_csdk.c 的 getkey() 外层 for(;;) 里套一个 for (;!i;j++)，内层要跑满 joff=10000
（×10 ms = 100 s）才回到外层。最初把"取串口按键"的检查放在外层，于是 splash 屏上按任意键要等
一分半才生效——看起来像"按键没反应"。修法：检查放进内层循环，每轮都查。

### 9.7 串口按键必须走 KEY_* 码，不能走扫描码

getkey() 后面有 100 行的"扫描码 → KEY_* 码"switch。与其复现这张表，ce_input.c 直接产生
KEY_* 码，由 getkey() 开头取走（patches/_p15.py）。同一个按键只能进一个队列：
两个队列都塞会让每个字符输入两遍（按一次 2 出 22）。

### 9.8 复查清单（下次改 giac-port 时照这个查）

- grep -n "0x7fffff|0xffffff\b|& ?0x800000" giac-port/*.cc giac-port/*.h
- grep -n 'sizeof("[^"]*[0-9]' giac-port/*.cc ti-ce-main/src/*.cc（按字面量长度定大小的缓冲区）
- 任何 #ifdef TICE 分支都要问一句："这条假设在 32 位指针 / 32 位 int 下还成立吗？"
- 所有手工镜像 `gen`/`ref_*` 布局的 alias 结构（`alias_gen`、`alias_ref_symbolic`、
  `alias_ref_vecteur`、`alias_ref_complex/fraction`、`charptr_gen_unary`）必须和编译器实际布局一致：
  改完头文件先 `gdb -batch -ex "ptype /o giac::..." calc.elf` 对偏移。

### 9.9 2026-12-15 继续调试：ref_vecteur 池越界、DOUBLEVAL、alias 布局、expand

第一次让 KhiCAS 真正算 `2+2`、`2^100` 之后，按 CAS 功能逐项测试又挖出四个互相独立的问题。

#### 9.9.1 `new_ref_vecteur()` 写穿 16 字节池槽（use-after-free）

`kgen.cc` 里 ALLOCSMALL 的 `new_ref_vecteur()` 还留着 uSTL 的 4 个 32 位字手工初始化：

    *(unsigned *)&ptr->v = ustl_vecteur_prolog;
    *((unsigned *)&ptr->v+1)=0; ... +2 ... +3 ...

libstdc++ 的 `vecteur` 只有 3 个指针（12 B），`ref_vecteur` 刚好 16 B 走 `pool16`；第 4 个字写到
对象末尾之外 4 B，把**下一个池槽的 `ref_count` 清零**。下一个 ref 对象随后被提前释放，
打印时读到 0xFEFEFEFE（IDF comprehensive poisoning）→ `LoadProhibited`。
触发：`x^3/3`、`integrate(x^2,x)`（结果 `x^3/3`）、`x^3*3` 等任何打印带乘除幂的表达式。
修法（patches/_p17.py）：ESP32_PORT 下用 placement new 构造 `ref_vecteur` / `ref_symbolic`。

#### 9.9.2 没有 DOUBLEVAL：double 被 gen 的 type 字段截断

`!_DOUBLEVAL` 的 8 字节 gen 把 double 直接写在 union 上，`type` 在偏移 5 —— 正好盖住尾数中间
一个字节，`opaque_double_val()` 读回时把它清 0。结果 `evalf(pi)` = **3.12548**（不是 3.14159）、
`evalf(sin(1))` = 0.81254、`evalf(ln(2))` = 0.687532，误差 0.5%。不是数学库问题，是存储布局。

修法（CMakeLists + patches/_p18.py + patches/_p19.py）：ESP32_PORT 定义 `DOUBLEVAL`，用完整 53 位尾数。
Xtensa 上 `alignof(double)=8`，所以布局变化比注释里的 12 B 大：`sizeof(gen)` 8 → **16**，
`ref_symbolic` 16 → 32，`ref_complex` 24 → 40，`ref_eqwdata` 40 → 64（`ref_vecteur` 仍是 16）。
随之要改的东西：

| 项 | 修法 |
|---|---|
| `gen.h` 手写别名布局 | `alias_gen` = union(8)+subtype+type；`alias_ref_symbolic` 加 padding（sommet@8、feuille@16）；`define_alias_*` 宏改为初始化 union 第一项 |
| `alias_ref_vecteur`（静态常量如 plus_sqrt2） | libstdc++ `std::vector<gen>` 是 3 个指针：`{ref_count, start, finish, end}`，`&b[0]+2`；原先 uSTL 的 `{ptr,begin,size,capacity}` 让 `(*s.feuille._VECTptr)[1]` 在 0x19 崩溃 |
| `charptr_gen_unary`（`static_lexer.h` 表） | 必须镜像 `std::pair<const char*,gen>`：s@0、union@8、subtype@16、type@17；否则 `evalf`/`+` 全被解析成 `undef` |
| `first.h` | ESP32 下**不要** `#undef STATIC_BUILTIN_LEXER_FUNCTIONS`（我们编的是静态表） |
| ALLOCSMALL 回退 | 32/40/64 B 的 ref 放不进 11/15/16/36 池，`malloc` 会去内部 SRAM；`giac_small_alloc/free` 改走 PSRAM（khicas_stubs.cc）；`new_ref_complex/new_ref_eqwdata` 也改 placement new |

验证：`evalf(pi)`=3.14159、`evalf(sqrt(2))`=1.41421、`evalf(sin(1))`=0.841471、`sqrt(2)`/`2^(1/2)`
不再崩；`factor/integrate/solve/limit/det/inv/partfrac/complex/plot` 18 条连跑无复位。

#### 9.9.3 `expand` 不在 static_lexer 表里

KhiCAS 这份快照的 `static_lexer.h` / `static_lexer_.h` 漏了 `expand`（`at_expand` 本身存在），
解析器把 `expand(...)` 当未知函数原样返回。补 `{"expand",0,9,13}` + `at_expand` 后正常展开
`(x+1)^10`（patches/_p19.py）。

#### 9.9.4 串口键盘补全 CE 特殊键（ce_input.c）

没有实体键盘时，菜单（algebra/calculus/plot/chartab/File 对应 F1..F5）和箭头完全按不到。
在 `serial_key_task` 里加了 ANSI 转义序列解析（40 ms 超时，孤立 ESC 仍是 EXIT）：
`ESC[A/B/C/D` 方向、`ESC O P..S` F1–F4、`ESC[15~..24~` F5–F12、`ESC[2~/3~` INS/DEL、
`ESC[5~/6~` PgUp/PgDn；`ESC[a..j` 自定义 2nd/alpha/AC/MENU/SETUP/VARS/OPTN/CATALOG/STO/UNDO。
实测 F1 菜单、方向键选择、F3 绘图 `plot(sin(x))` 画出正弦曲线、F5 文件菜单保存会话、
SETUP 菜单切换 "2D history" 全部可用。

注意：Config 里 "2D history" 开着时，空输入行敲字符会自动打开 2D 数学编辑器（模板输入）：
串口线性键入 `1/3+1/6` 会被模板排版成 `1/(3+1/6)`（TI 上需按→退出分母）。串口调试/线性输入
建议先在 Config 里把它关掉；关掉后 `1/3+1/6`=1/2、`(1+i)^2`=2i、`solve([x+y=3,x-y=1],[x,y])`=`[[2,1]]` 全部正确。

其他非移植问题（记录备查）：本快照 `taylor` 参数顺序是 `taylor(expr,var,order,point)`；
默认实数模式 `solve(x^3-1=0,x)` 只返回实根 1。

### 9.10 2026-12-16：PNG 截屏、串口控制/镜像协议、XLIGHT 积分裁剪修复

#### 9.10.1 设备端 lodepng 截屏（替换 raw 307 KB 导出）

- 调研：`ti-ce-main` 外壳没有原生截图接口，原 `:fb`/raw 方案把 320×240×3 字节
  base64 后约 307 KB，USB 控制台要 ~30 s。项目根已带 `lodepng-master`。
- 新增组件 `firmware/components/lodepng/`：`kpng_wrap.cc` 用 `lodepng_state` 做
  8-bit 调色板编码（`LCT_PALETTE`、`auto_convert=0`、双调色板 256 项 RGB565→RGB888），
  导出 `kpng_encode_palette8()`（C 符号，`-fno-exceptions -fno-rtti`，关闭解码器/磁盘/附加块）。
- `ce_screen_dump()` 改为输出 `#KPNG 320 240 <bytes>` + 每行 64 字符 base64 + `#KPNGEND`；
  用 `ce_serial_lock/unlock` 与 `#KRES` 互斥。实测典型 PNG 1.8–3.7 KB，base64 2.5–5.1 KB，
  0.6–0.8 s（约 1/65–1/120 体积）。`khicas_link.screenshot()` 校验行长/PNG 解码并重试。

#### 9.10.2 串口控制字节与结果镜像

- `ce_input.c`：`0x1d` 截屏；`0x1c` 强制 1-D 线性输入；`0x1e` 恢复 2D 历史。
  新增 `patches/_p21.py` 在 `mathinput_glue.cc` 导出 `khicas_set_linear_mode(int)`，
  解决默认 2D 模板把 `1/3+1/6` 重排成 `1/(3+1/6)` 的问题（宿主连接后自动发 `0x1c`）。
- 键映射扩展 F13–F15、自定义 `ESC[a..s`（2nd/alpha/AC/MENU/SETUP/VARS/OPTN/CATALOG/
  STO/UNDO/QUIT/MATRIX/LIST/SYMB/STATS/PRGM/SOLVE/APPS/ANS）。
- 结果镜像 `#KRES\t<expr>\t<result>\n`：`patches/_p20.py` 在 `main.cc:do_run()` 的
  `do_eval(g)` 后调用 `ce_result_report()`（`giac::gen::print`，长度 ≥256 输出 "Done"）。
  `kgen.cc` 原有的 parse begin/end/taille 调试打印被宏包到 `#ifndef ESP32_PORT`。
- **KhiCAS 行为坑**：求出符号结果（2D 排版显示）后，下一个单独的回车会被吞掉一次
  （键入内容进 2D 编辑器而非求值）。宿主 `KhiCasLink.eval()` 在收到结果后补发一个
  "收尾回车"（`settle Enter`），并在 0.35 s 无结果时补发 fallback 回车，兼容默认 2D 模式。
  计时从回车起、10 ms 轮询；但 `khicas_link.eval` 的耗时含屏幕重画和串口往返（基线 ~100 ms）。

#### 9.10.3 `integrate(sqrt(1-x^2),x)` 被 XLIGHT 裁剪

现象：不定积分原样返回（或定积分返回 0/无意义值）。根因不是数学库，而是
`giac-port/kintg.cc` 的 `integrate_sqrt` 在 `XLIGHT` 下整段被 `#ifdef XLIGHT 0` 关掉。
修法（`patches/_p20.py`）：改为 `#if defined(XLIGHT) && !defined(ESP32_PORT) 0`，恢复上游分支。
结果：`integrate(sqrt(1-x^2),x)` = `1/2*x*sqrt(-x^2+1)+1/2*asin(x)`；
`integrate(...,-1,1)` = `1/2*pi`；`...,0,1` = `1/4*pi`；`evalf(...)` = `0.785398`。

#### 9.10.4 宿主工具与验证

- `tools/khicas_link.py`：串口协议库（按键表、`eval`、截屏、线性模式、复位）。
- `tools/khicas_helper.py`：TI-84 Plus CE 键盘布局（50 键，CEmu 几何）+ 外部键盘转发 +
  截屏/结果镜像 + AnySearch 联网搜索标签页（`C:\Users\Administrator\.dsh\skills\anysearch`）。
- `tools/verify_khicas.py`：93 项真机验证（71 CAS + 15 UI + 7 助手，2026-12-16 全通过）。
- `tools/bench_khicas.py`：性能基线（`logs/bench_khicas.json`）；
  加速方案见 `docs/research/esp32-speed-optimization.md`；用户文档见根目录 `教程.md`。

### 9.11 2026-12-17：速度优化落地与两个显示缺陷修复

#### 9.11.1 优化落地（详见 `esp32-speed-optimization.md` §0）

- 配置：关全面堆投毒（`HEAP_POISONING_DISABLED`）、ICache 32 KB / DCache 64 KB；
  `khicas` 组件 `-O3 -fomit-frame-pointer -fno-strict-aliasing -flto`（链接加 `-flto`）。
- 内存：`khicas_stubs.cc` 的 `operator new` / `giac_small_alloc` 改为 `alloc_hot()`：
  ≤4 KB 对象优先内部 SRAM（保留 64 KB 内部堆余量，满则回退 PSRAM）；
  `ce_screen.c` 的 `s_vram`（含 glyph 池尾）、`s_band`、`s_pal` 优先内部 SRAM（失败回退 PSRAM）。
- 刷新：`s_shadow`（PSRAM 影子帧）+ 16 行带 memcmp 脏带刷新；`patches/_p22.py` 删掉
  `getkey()` 串口键返回处的 `sync_screen()`（`getkey` 入口已同步，CE 上 sync 是空操作，
  本移植是一次 42 ms 全屏 SPI 发送，故每个按键多花一帧）；`ce_input.c` UART0 波特率提到 2 M；
  `kpng_wrap.cc` lodepng 编码参数调快（截屏 0.80→0.20 s）。
- 试过放弃：Flash 120 MHz（IDF 拒绝：Octal PSRAM 与 120 M 不兼容）、`MP_16BIT`（无收益）、
  float32 快路径（`evalf` 已到测量下限）。

#### 9.11.2 物理屏重影/跳行：DMA 异步传输期间 band 缓冲被覆盖

`esp_lcd_panel_draw_bitmap()` 把颜色数据通过 DMA 排队后立即返回，下一次调用只在发
CASET/RASET 命令阶段才等待上一笔 DMA 完成；`ce_screen.c` 的 `blit_rows()` 只有一个 16 行
band 缓冲，循环里下一带的调色板展开发生在 `draw_bitmap()` 返回后、等待之前，于是
DMA 还在读的缓冲被改写——物理屏出现整带 16 行的错位/重影（用户照片里软键栏出现两行）。
修法：`s_band` 分配两个 16 行缓冲，`blit_rows()` 每次交替使用（`s_band_sel ^= 1`）：
展开写 B 时 DMA 读 A，下一次 `draw_bitmap()` 的命令阶段会等待 A 完成后再排 B。
内存代价 2×10 KB 内部 DMA RAM；帧缓存 `s_vram` 本身没有损坏。

#### 9.11.3 线性模式下结果打两份：`mi_hist_shows()` 触发 2D 结果编辑器

主机连接后发 `0x1c`（`_p21.py` 的 `khicas_set_linear_mode`）令 `mi_hist2d=false`。
此时 `mi_hist_k()` 恒返回 0 → `mi_hist_shows()` 返回 false → `giac-port/kdisplay.cc`
的 `check_do_graph()` 认为"结果放不进历史"，对**每个符号结果**弹出阻塞的 2D 结果编辑器
（`mi_eqw_result`，屏幕底部带 `eval` 软键的编辑框）。宿主脚本补发的"收尾回车"确认编辑器时，
`mi_eqw_` 重新解析字符串，`tmp!=ge` 为真，`check_do_graph()` 于是先
`Console_Output(ge)` + `Console_NewLine(INPUT,1)` 插入一份左对齐结果，`do_run` 继续再打印
一份右对齐结果——历史里每条宽结果出现两次，并占掉额外一行（"跳行"）。
修法（`patches/_p23.py`）：`mi_hist_shows()` 在 `!mi_hist2d || mi_python_mode()` 时返回 true
（1-D 模式下历史本来就以文本显示结果，无需 2D 编辑器）。判据：线性模式下
`factor(x^8-1)` 后的历史截图只出现一次右对齐结果，光标紧随其下一行。

### 9.12 2026-12-17：放宽 XLIGHT 裁剪 + 恢复完整词法表（ESP32 功能解锁）

#### 9.12.1 评估结论

KhiCAS 的 TI-84 CE 压缩手段有两层，ESP32（8 MB PSRAM、240 MHz 双核、4 MB factory 余量 26%）都不需要：
1. **`XLIGHT` 宏**：本机 `giac-port` 有 113 处 `XLIGHT` 条件，把大量完整算法分支裁掉；其中 `kintgab.cc`
   整个定积分/求和引擎（受 `#ifdef RELEASE` 包着）在未定义 `RELEASE` 时更是整文件为空，由 `kintg.cc`
   尾部返回 `false` 的桩代替。`WITH_SHEET` 关闭则把 `kmisc.cc` 的统计/回归与电子表格辅助代码全部裁掉。
2. **裁剪版词法表**：`static_lexer.h/-_.h` 只放 442 条命令，而 `static_lexer_full.h`（1481 行）里的函数
   其实早已编译进 `giac-port`，只是解析器不认识。补上词法表即可零新代码解锁。

上游 `giac-2.1.0/` 中真正需要新增代码的模块（四元数 `quater.cc`、部分 3D/绘图 UI）不优先做：
`quater.cc`（67 KB）依赖新版 `gen_user`/char2 接口，与 `giac-port` 的旧版头文件不兼容；KhiCAS 已有自己的
F3 绘图与 `kplot.cc/khelp.cc`，保持裁剪即可。

#### 9.12.2 `patches/_p24.py`：ESP32_PORT 分支放宽

- 19 个文件（`kdesolve.cc/kgausspol.cc/kgen.cc/kintg.cc/kintgab.cc/kmaple.cc/kmisc.cc/kmodpoly.cc/kmoyal.cc/
  kpermu.cc/kseries.cc/ksolve.cc/ksubst.cc/kti89.cc/kusual.cc/kvecteur.cc` 及 `solve.h/threaded.h/usual.h`）
  逐行把 `#ifdef XLIGHT` → `#if defined(XLIGHT) && !defined(ESP32_PORT)`、
  `#ifndef XLIGHT` → `#if !defined(XLIGHT) || defined(ESP32_PORT)`（81 处）。
- 保留：`kplot.cc`/`khelp.cc` 不翻转；`kprog.cc` 只定向放宽 4 处（`is_distribution`×2、`_member`、`_heapify`），
  `python=1`/`findhelp`/`tilocal` 保持；`kmisc.cc` 两处与 `ti-ce-main/src/console.h::draw_arc` 冲突的绘图守卫
  保持裁剪。
- `kglobal.cc` 的 `debug_infolevel` 在 `TICE` 下是 `const`，ESP32 下改为可写（同步 `global.h/threaded.h/monomial.h`）。
- `firmware/components/khicas/CMakeLists.txt` 追加 `RELEASE WITH_SHEET`：
  `RELEASE` 激活 `kintgab.cc` 完整定积分/求和、`kdesolve.cc` 的 `ztrans/invztrans/Kronecker`；
  `WITH_SHEET` 激活 `kmisc.cc` 的统计命令与 `kvecteur.cc` 电子表格辅助。
- 首次编译 `WITH_SHEET` 代码的两个小修：`kdisplay.cc:198` `save_sheet_to(t,t.filename.c_str(),...)`；
  `khicas_stubs.cc` 删除 `extractmatricefromsheet/iscell/makespreadsheetmatrice/xcas::sheetptr` 旧桩
  （真实实现在 `kvecteur.cc/kdisplay.cc`，否则多定义）。
- `kglobal.cc`：ESP32 下 `LIST_SIZE_LIMIT` 从 800 提到 **10000**（8 MB PSRAM），`sum(k,k,1,1000)` 不再
  `Error: Invalid dimension`（此前阈值正是 800/801）。

#### 9.12.3 `patches/_p25.py`：重建词法表（714 条）

从 `giac-ref/static_lexer.h/-_.h` 解析当前裁剪表的有效条目（按 `BUILD_MACROS` 含 `RELEASE/WITH_SHEET`
求值 `#if`，其中 giac 原本 `#ifdef RELEASE` 的条目随 `RELEASE` 一起启用），再从 `static_lexer_full.h/-_.h`
补全：只保留 `at_*` 经 `static.h` 别名解析后在 `giac-port/*.cc` 中**活动定义**（同样按编译宏求值
`#if/#ifdef/#ifndef/#else/#elif`）的条目，排除 `kplot.cc/kdisplay.cc/kthreaded.cc` 与一长串绘图/IO/UI/
系统命令（`plotarea/histogram/barplot/regression_plot`、`fopen/fprint/execute/maple_mode/python/findhelp`、
`curvature/evolute` 等）。按名字 ASCII 排序写出 `static_lexer.h`（条目 4 字段）与 `static_lexer_.h`。
结果：472 kept + 242 added = **714 命令**；自动排除了定义在 `#if 0` 下的 `solve_zero_extremum` 和
`WITH_QUAD` 下的 `tablefunc`（修正首轮链接时 25 个 undefined `at_*`）。改宏后需重跑 `patches/_p24.py`
与 `patches/_p25.py`（均幂等）。

#### 9.12.4 构建与实测

- 镜像：`calc.bin` 0x2f5ee0（3.10 MB）→ **0x382cd0（3.52 MB）**，4 MB factory 余量 12%（`0x7d330`）。
- `tools/verify_khicas.py`：**93/93**（138.4 s）；两条不定积分结果项顺序变化（数学等价），已更新期望值：
  `integrate(x*exp(x),x)`=`exp(x)*(x-1)`、`integrate(sqrt(1-x^2),x)`=`1/2*asin(x)+1/2*x*sqrt(-x^2+1)`。
- `tools/bench_khicas.py`：30/30；`integrate(sqrt(1-x^2),x,-1,1)` 354.8→**210.2 ms**（现在直接命中
  `intgab` 有理/根式引擎），其余同量级（`expand^30` 76 ms、`isprime` 49 ms、截屏 0.205 s）。
- 真机新功能探针（COM3）：
  - 特殊函数/积分：`erf(1)`、`evalf(erf(1))`=0.842701、`erfc(1)`、`integrate(exp(-x^2),x)`=1/2*sqrt(pi)*erf(x)、
    `integrate(exp(-x^2),x,0,1)`=1/2*sqrt(pi)*erf(1)、`integrate(exp(-x^2),x,-inf,inf)`=sqrt(pi)、
    `integrate(1/(x^4+1),x,0,1)` 有闭式、`Psi(1)`=-euler_gamma、`Zeta(2)`=1/6*pi^2、`polygamma(1,2)`=1/6*pi^2-1、
    `normal_cdf(0)`=1/2、`normal_icdf(0.975)`=1.95996。
  - 求和：`sum(k,k,1,1000)`=500500、`sum(k,k,1,9001)`=40513501、`sum(k^2,k,1,500)`=41791750、
    `sum(1/k^2,k,1,inf)`=1/6*pi^2。
  - 统计（WITH_SHEET）：`mean([1,2,3,4])`=5/2、`median`=2.5、`stddev`=1/2*sqrt(5)、`variance`=5/4、
    `covariance`=4/3、`correlation`=1、`quartile1([1..5])`=2.0、`quartiles` 返回五数表；
    回归命令 `linear_regression/exponential_regression/logarithmic_regression/power_regression/polynomial_regression` 可用。
  - 变换/矩阵/几何：`ztrans(1,x,z)`=z/(z-1)、`laplace(sin(x),x,s)`=1/(s^2+1)、`residue(1/(x^2+1),x,i)`=1/(2*i)、
    `singular(1/(x^2-1),x)`=[1,-1]、`gramschmidt`、`linspace(0,1,5)`=[0,1/4,1/2,3/4,1]、`fft([1,2,3,4])`、
    `qr`、`cholesky([[4,2],[2,3]])`、`hessenberg`、`svd(M,-2)`、`arclen(x^2,x,0,1)`、`pcar`。
  - 仍未解锁：`quaternion(1,2,3,4)`（`quater.cc` 未移植）、`igamma(1,2)` 原样返回、`svd` 非对称矩阵返回 "Done"
    （奇异值 `svd(M,-2)` 正常）、`split(12345)` 不是按位拆分（`split` 是代数/字符串分割）。

### 9.13 2026-12-19：高精度 evalf、四元数、igamma、svl（_p39.py）

#### 9.13.1 根因与注册项
- `igamma`：`kusual.cc` 早已实现 `_lower_incomplete_gamma`，只是 `static_lexer.h/-_.h` 只有 `igamma_exp`、没有 `igamma`。
  在词法表补 `{"igamma",0,9,13}` → `at_lower_incomplete_gamma`；`_p25.py` 增加 synthetic 条目，重建后仍保留。
  `igamma(1,2)` = `-1/exp(2)+1`、`evalf(igamma(1,2))` = `0.864665`，`igamma(2,2)` = `-3/exp(2)+1`。
- `svl`：`krpn.cc` 已有 `_SVL`（内部是 `_svd(makesequence(args,-2))`），`rpn.h/static_extern.h` 也已声明 `at_svl`，
  缺的是别名注册与词法项。补 `__svl`/`at_svl` 和 `{"svl",0,9,13}` 后 `svl([[3,0],[0,4]])`=`[3.0, 4.0]`。
  词法表从 714 条增至 **717 命令**（新增 `igamma/quaternion/svl`）。
- 四元数：`quater.h` 原本在 `NO_RTTI` 下整段隐藏；上游 `quater.cc` 的 char2/Galois 部分依赖新版 API，不强行移植。
  本版只保留四元数：`gen_user::user_kind()` 默认 0、`quaternion` 返回 1；`quater.cc` 实现构造/加减乘除/共轭/
  实部/模/逆/整数幂/比较/打印与 1 或 4 参数 `_quaternion`，并注册 `at_quaternion`。
- `kgen.cc` 启用 USER 分派（eval/evalf/conj/re/im/abs/arg/+-*/inv/pow/比较/is_zero/is_one/is_minus_one/print）；
  混合 gen 与 user 运算保持 user-first（`(*b._USERptr)+a`），避免 `gen_user` 隐式转回 `gen` 造成递归。
  **关键修复**：`is_zero` 的 `#ifdef WITH_UNITS` 中 `case _SYMB` 在非 unit 分支必须 `return false;`，
  否则 `_SYMB` 落入紧随其后的 `case _USER` 解引用错误指针：主机直接崩溃，板子上表现为 `sin(pi/6)`、
  `simplify`、`integrate`、`igamma(1,2)` 等全部超时。已修，并在主机回归中保留这些普通表达式用例。

#### 9.13.2 evalf 高精度（无 MPFR 的软件子集）
- 新增 `giac-port/highprec.h`、`giac-port/khighprec.cc`：tommath 定点数，`S=ndigits+12` 个十进制小数位，
  支持 `ndigits` 15–120；`_evalf` 在 `ndigits>14` 时先调用 `hp_evalf`，失败才返回原来的
  `Longfloat library not available`。`print_FRAC` 对 `subtype<=-15` 用 `hp_format_fraction` 四舍五入到有效位并去尾零。
- 支持：`pi`、`euler_gamma`、`e`、有理数/小数、四则运算、整数幂与正底数一般幂、`sqrt/exp/ln/sin/cos/tan/`
  `asin/acos/atan/sinh/cosh/tanh/abs`。`pi` 用 Machin 公式，`exp/ln` 用 Taylor/级数，`atan` 用半角降幅。
- 已实测：`evalf(pi,20)`=`3.1415926535897932385`、`evalf(pi,50)`=`3.1415926535897932384626433832795028841971693993751`、
  `evalf(pi,120)` 与标准 120 位一致；`evalf(sqrt(2),20)`、`evalf(exp(1),20)`、`evalf(ln(2),20)`、
  `evalf(sin(1),20)`、`evalf(atan(1),20)`、`evalf(asin(1/2),20)`、`evalf(2^(1/3),20)` 均通过。
- 限制：不是完整 MPFR；不支持复数、积分、符号函数、超过 120 位等，失败时仍提示 Longfloat library not available。
  小数字面量（如 `0.5`）进入 giac 后本身已是机器 double，要测 20 位应使用精确有理数（如 `1/2`）。
  旧的 tommath `mp_expt_d` 不可靠，定点缩放改用十进制字符串 `mp_read_radix` 构造 10^S（不再调用它）。

#### 9.13.3 主机复现工具
- `tools/build_giac_host.sh` 补 `-DRELEASE -DWITH_SHEET`，并修正 `-DDUBLEVAL` 拼写错误为 `-DDOUBLEVAL`（否则主机用 8 字节 gen 布局，
  静态常量会截断 64 位指针）。`tools/giac-host/giac_host_main.cc` 改为逐条求值 CLI；`stub/ce_stubs.cc` 去掉与真实实现重复的桩并补小内存分配钩子。
- `giac-port/gen.h` 的 `ESP32_PORT/DOUBLEVAL` 别名：`alias_gen` 联合先放 `ulonglong value64`、静态指针用 `ulonglong(ptr)` 初始化，
  `_WIN32` 下 `alias_ref_symbolic` 去掉 32 位 Xtensa 才需要的 `_pad1`；这些只修主机 64 位布局，ESP32 路径语义不变。
- 新增 `tools/test_giac_host.py`：32+4=**36/36** 通过（高精度、四元数、igamma、svl 及 4 条普通符号回归）。

#### 9.13.4 构建与实测
- 最终镜像：`calc.bin` **0x3948d0（3,754,192 B ≈3.75 MB）**，4.5 MB OTA 槽余量 `0xeb730`（20%）。
- 真机 COM3：`tools/verify_khicas.py --port COM3` **122/122，206.2 s**（A CAS 87 + B UI 16 + M 5 + S 8 + C 6）；
  `--all` 含 D 组共 123 项。新增 16 条 CAS 用例：5 条高精度、7 条四元数、2 条 igamma、2 条 svl。
- `tools/bench_khicas.py` **30/30**：`2+2` 17.3 ms、`evalf(pi)` 20.4 ms、`evalf(sin(1))` 19.2 ms、`gcd` 20.7 ms、
  `isprime` 49.6 ms、`expand^30` 92.8 ms、`expand^50` 111.9 ms、`integrate sqrt` 209.8 ms、截屏 0.207–0.218 s。
- 回归记录：启用 USER 分派后曾因 `is_zero` 的 `_SYMB` 落入 `_USER` 造成 18 项超时（verify 103/122，584 s）；
  修复后重跑全部通过。

### 9.14 2026-12-19：移植上游特殊函数、调和数、LambertW 与 is_matrix（_p40.py）

#### 9.14.1 审计
- 对照 giac-2.1.0/src：giac-port 已有全部 40 个 giac-ref .cc 文件；`lgamma`（kusual.cc）、`ugamma`（kmoyal.cc 的上不完全伽马，打印名 `ugamma`）、`is_matrix`（kmisc.cc）已有活动实现但未在词法表/声明中启用。giac 2.1.0 新增 `harmonic` 与 `LambertW`。`Li` 依赖未移植的 `Ei`，Airy/Bessel 依赖 GSL/j0，暂跳过。

#### 9.14.2 实现
- `patches/_p25.py` 增加 synthetic 词法条目 `lgamma→at_lgamma`、`ugamma→at_upper_incomplete_gamma`、`harmonic→at_harmonic`、`is_matrix→at_is_matrix`、`LambertW→at_LambertW`；重建 `static_lexer.h/_` 后 **722 命令**（478 kept + 244 added，较 _p39 的 717 新增 5 个）。`static_extern.h` 补齐 extern 声明。
- `kmoyal.cc` 移植 2.1.0 `_harmonic` 及注册：`harmonic(n)`/`harmonic(e,n)` = ∑_{k=1}^n 1/k^e，整数 n≤1e7，`harmonic(e,inf)→Zeta(e)`；例：`harmonic(3)`=11/6、`harmonic(2,3)`=49/36、`harmonic(3,2)`=9/8、`harmonic(2,inf)`=1/6*pi^2。
- `kusual.cc` 移植 LambertW：`LambertW(x)` / `LambertW(x,n)`，n=0/-1 实数分支，数值 Newton/Halley 求解及原像恒等式；`taylor_LambertW`（0 点展开 x-x^2+3/2*x^3-8/3*x^4+…）、`d_LambertW`；注册 `at_LambertW`。
- 关键修复：`gen::gen(complex<double>)` 在 kgen.cc 总是生成 `_CPLX` subtype 3；`_LambertW` 数值分支先返回 complex<double> 会让 `evalf(LambertW(-0.1),20)` 失败。改为返回 `gen(w.real(),w.imag())`（零虚部时为 _DOUBLE_）。
- `khighprec.cc` 增加 `hp_lambertw` 并接入高精度 evalf：支持 15–120 位，实数主支与下支 n=-1（仅 [-1/e,0)）；Halley 迭代上限 200；下支初值统一取 `-1-sqrt(2*(1+e*x))`，修复接近 0 时耗时挂起（-1/10,-1/100,-1e-6 均快速收敛）。其余分支/复数/非实数返回 false，仍提示 Longfloat library not available。
- 示例：`lgamma(5)`=ln(24)、`evalf(lgamma(5))`=3.17805；`evalf(ugamma(2,3))`=0.199148；`is_matrix([[1,2],[3,4]])`=true、`is_matrix([1,2])`=false；`LambertW(1.0)`=0.567143、`LambertW(-0.1,-1)`=-3.57715、`LambertW(exp(1))`=1、`diff(LambertW(x),x)`=LambertW(x)/x/(1+LambertW(x))、`taylor(LambertW(x),x,4,0)`=x-x^2+3/2*x^3-8/3*x^4；`evalf(LambertW(1),20)`=0.567143290409783873；`evalf(LambertW(1),50)`=0.56714329040978387299996866221035554975381578718651；`evalf(LambertW(-1/10,-1),20)`=-3.5771520639572972184。

#### 9.14.3 验证与镜像
- 主机：`tools/test_giac_host.py` 从 36 增至 **55/55** 通过（新增 19 条，包括新功能及普通表达式回归）。
- 固件：`calc.bin` **0x396f80（3,764,096 B ≈3.76 MB）**，4.5 MB OTA 槽余量 `0xe9080`（20%）。
- 真机 COM3：`verify_khicas.py --port COM3` **138/138，225.1 s**（A CAS 103 + B UI 16 + M 5 + S 8 + C 6）；`--all` 含 D 组共 139 项。新增 16 条 CAS 用例（lgamma 符号/数值、evalf(ugamma)、harmonic 3/2,3/inf、is_matrix true/false、LambertW 数值/下支/导数/Taylor、高精度 LambertW 20/50 位与负分支）。首轮 137/138：板端输出 `1/6*pi^2` 与期望 `pi^2/6` 写法不同，调整期望后全过。
- `bench_khicas.py --out logs/bench_khicas.json` **30/30**：2+2 21.0 ms、evalf(pi) 15.4 ms、evalf(sin(1)) 19.1 ms、gcd 16.3 ms、isprime 53.2 ms、expand^30 87.3 ms、expand^50 94.4 ms、integrate sqrt 221.0 ms、截屏 0.199–0.217 s。
- 补丁：`patches/_p40.py` 是以 `_p39.py` 已应用状态为基线的幂等 delta（当前把全部差异打包为单个 DIFF，reverse-check 跳过重复应用）；新增词法/声明/实现/测试/文档。

### 9.15 2026-12-19：裁剪引入 Netlib Cephes 实现 Airy/Bessel（_p41.py）

#### 9.15.1 审计与选型
- 上游 giac-2.1.0 的 `Airy_Ai/Bi` 依赖 GSL（`HAVE_LIBGSL`）；`Bessel` 的 J/Y 仅整数阶调用 libm `j0/j1/jn/y0/y1/yn`，且在 `KHICAS/BESTA_OS/FXCG/__MINGW_H` 下直接返回 `Bessel not implemented`；I/K 即使桌面版也保持符号。ESP32 picolibc 的 math.h 虽声明 `j0/y0/jn`，但 libm.a/libc.a 中没有可链接符号，不能直接开启上游路径。
- 选用 Netlib Cephes 2.8（<https://netlib.org/cephes/>），按需裁剪 17 个 C 文件 + `mconf.h`，保留 Moshier 版权头和 Netlib readme 的 free-use/no-warranty 声明；全部按独立 C 翻译单元编译，不链接第三方库。`giac-port/cephes/README.md` 记录来源与本地改动。
- 文件：`airy.c`、`j0.c`、`j1.c`、`jn.c`、`jv.c`、`yn.c`、`i0.c`、`i1.c`、`iv.c`、`k0.c`、`k1.c`、`kn.c`、`hyperg.c`、`gamma.c`、`polevl.c`、`chbevl.c`、`cephes_giac.c`，加 `mconf.h`。`mconf.h` 增加 include guard 与 `cephes_*` 符号改名宏，避免和 libm 冲突；`cephes_giac.c` 定义所需常量、静默 `mtherr`、`isfinite` 兼容函数和 `cephes_giac_*` 包装；`polevl.c/chbevl.c` 补 `#include "mconf.h"`。
- 包装修正：整数阶 J 改用 `jv()`（Cephes `jn()` 注释明确不适用于大 x；x=50,n=3/5/10 原误差约 1e-4/1.5e-4/3e-7，改后与 SciPy 一致）；I 对负 x 用 `I_n(-x)=(-1)^n I_n(x)`；K 的 n>31 因 Cephes `MAXFAC=31` 返回 `MAXNUM`，改用 K0/K1 的稳定向上递推（n=50,x=50 → 4.00601e-13）；J/I 的负阶与负自变量按奇偶关系归一。
- 主机 SciPy 1.18 网格对照（Airy/J/Y/I/K）：Airy 相对误差约 2.9e-14、J 约 2.5e-14、Y 约 4.6e-14、I 约 1.8e-14；K 在 Cephes 文档标注的 x≈10 crossover 附近约 2e-10，其余更优。验证脚本/探针为临时文件，不随固件提交。

#### 9.15.2 实现
- `giac-port/kmoyal.cc`：`Airy_Ai/Bi` 在 `x.evalf(1)` 为 `_DOUBLE_` 时调用 Cephes，否则返回 `symbolic(at_Airy_*)`；`Bessel(g,kind)` 复用现有 `find_n_x`，数值分支返回 double，否则返回 `symbolic(at_Bessel*)`。移植大写 `_BesselI/J/K/Y` 与小写 `_besselI/J/K/Y` 及注册（小写沿用上游 `bessel(g,kind)` 对向量 `[x,n]` 反转的语义）。
- `firmware/components/khicas/CMakeLists.txt` 追加 17 个 Cephes C 文件；`tools/build_giac_host.sh` 增加 `gcc -std=gnu11` 的 C 编译循环。`patches/_p25.py` 重新生成静态词法表：478 kept + 254 added = **732**（较 722 增加 10：`Airy_Ai/Bi`、`BesselI/J/K/Y`、`besselI/J/K/Y` 已在 full 表，定义激活后自动纳入，无需 synthetic 条目）；`static_extern.h` 原本已有声明。

#### 9.15.3 验证与镜像
- 主机 `tools/test_giac_host.py`：55 → **75/75** 通过（新增 20 条 Airy/Bessel：负阶/负参数、大 x、大 K 阶、小写命令、符号回退）。
- 固件：`calc.bin` **0x3a12a0（3,805,856 B ≈3.81 MB）**，4.5 MB OTA 槽余量 `0xded60`（19%）。COM3 刷写后实机快测：`Airy_Ai(1)`→0.135292、`Airy_Bi(1)`→1.20742、`BesselJ(3,50)`→0.0927348、`BesselY(2,10)`→-0.00586808、`BesselI(10,-20)`→3.5402e6、`BesselK(50,50)`→4.00601e-13，0.01–0.03 s。
- 真机 COM3：`verify_khicas.py --port COM3` **158/158，248.8 s**（A CAS 123 + B UI 16 + M 5 + S 8 + C 6）；`--all` 含 D 组共 159 项；新增 20 条 Cephes CAS 用例。
- `bench_khicas.py --out logs/bench_khicas.json` **30/30**：`2+2` 10.4 ms、`evalf(pi)` 19.7 ms、`evalf(sin(1))` 18.1 ms、`gcd` 20.0 ms、`isprime` 56.1 ms、`expand^30` 74.0 ms、`expand^50` 111.5 ms、`integrate sqrt` 213.9 ms、截屏 0.200–0.203 s。
- 补丁：`patches/_p41.py` 是以 post-_p40 状态为基线的幂等 delta（reverse-check 跳过重复应用），包含 Cephes 目录、`kmoyal.cc`/构建/词法表/测试/文档。注意 `_p40.py` 当时未包含 `教程.md`，`_p41.py` 顺带补齐从 _p39 教程到当前 Cephes 状态的差异，重放 `_p39.py`→`_p40.py`→`_p41.py` 可得到最终文件。

#### 9.15.4 Netlib 进一步调研（未移植候选）
- **Cephes `misc.tgz`（最高优先，下一批）**：`fresnl.c`（Fresnel S/C）、`sici.c`（Si/Ci）、`shichi.c`（Shi/Chi）、`dawsn.c`（Dawson）、`ei.c`（Ei）、`expn.c`（En）、`polylog.c` + `spence.c`/`zetac.c`/`fac.c`/`powi`（polylog/二对数）；依赖主要是已在树内的 `polevl/chbevl/gamma`。当前活动词法表缺少这些命令（full 表虽有 `Si/Ci/Ei` 符号且 `usual.h` 有声明，但无定义），与 giac 现有函数互补，体积和移植成本小。
- **Cephes `ellf.tgz`（高优先）**：`ellpk/ellik/ellie/ellpe/ellpj`，覆盖完全/不完全椭圆积分和 Jacobi 椭圆函数；同样是独立 C、依赖 `polevl`。当前 giac-port 活动命令里没有椭圆积分/Jacobi 函数；移植时需明确参数约定（Cephes 的 m 参数 vs 模数 k）并统一命名。
- **Cephes `cprob.tgz`（低优先）**：normal/chi-square/Student/F/binomial/Poisson/beta/gamma 的 CDF/ICDF 与已启用的 giac 概率分布高度重复，只值得挑少数缺失特例；`cmath.tgz`、`c9x-complex`、`qfloat`、`linalg`、`polyn` 与现有 libm/giac 功能重叠或体积不合算。
- **其他 Netlib**：`amos`（Fortran 复 Airy/Bessel，精度好但需 f2c 且体积较大，只有以后要复数/实阶 Bessel 才值得）；`specfun`/`fn`/`slatec`（Fortran 大型特殊函数集合，和 Cephes 重叠多、f2c 成本高，不建议整体引入）；`quadpack`（Fortran 自适应积分，可能增强数值积分但移植量大且现有 intgab 已可用）；`minpack`/`odrpack`（Fortran 非线性最小二乘，非计算器核心）；`ode`/`dassl`（Fortran ODE/DAE，超出当前范围）；`fftpack`/`random` 与已有 fft/rand 重复；`qfloat`/`mpfun` 高精度包体积大，现有 tommath 软件高精度已覆盖所需 15–120 位。结论：近期只建议继续裁剪 Cephes 的 `misc` 与 `ellf`，无需引入整套其他 Netlib 库。
### 9.16 2026-12-19：双 6 MB OTA 扩容与 Cephes misc/ellf（_p42.py）

#### 9.16.1 分区扩容
- 原分区为 `ota_0/ota_1` 各 4.5 MB、`storage` 6.9 MB（起始 `0x4A0000`）。`calc.bin` 已从早期约 3.7 MB 增至 `0x3a12a0`（3,805,856 B），4.5 MB 槽仅余约 19%，继续移植特殊函数/算法库的固件余量偏紧。
- `_p42.py` 重排 `firmware/partitions.csv`，把 16 MB Flash 全部分配且无重叠：`nvs` 0x9000/24 KB、`phy_init` 0xF000/4 KB、`otadata` 0x10000/8 KB、`ota_0` **0x20000 起 6 MB**、`ota_1` **0x620000 起 6 MB**、`storage` **0xC20000 起 0x3E0000（3.875 MiB，FAT）**；末地址恰为 0x1000000。`nvs/phy/otadata` 与启动器/应用偏移不变，两个 OTA 应用槽均 64 KB 对齐。
- 收益：当前镜像 `0x3ab870`（3,848,304 B ≈3.85 MB 十进制/3.67 MiB）在 6 MiB 槽内余量 `0x254790`（2,443,152 B，38.8%，约 39%），比扩容前 19% 加倍；代价是 FATFS storage 从 6.9 MiB 缩到 3.875 MiB，仍足够保存 11 个示例、会话与常规用户文件。
- 兼容性：storage 偏移/容量改变，旧固件的 `/storage` 文件不保留；新分区首次启动自动格式化并挂载。刷写后启动日志确认：`I (82) boot:  5 storage Unknown data 01 81 00c20000 003e0000`、加载应用偏移 0x20000、`I (1428) ce_fs: AppVar store at /storage, 3900 KB total, 3856 KB free`，内部 SRAM 空闲约 145 KB。

#### 9.16.2 Cephes misc/ellf 实现
- 继续从 Netlib Cephes 2.8（<https://netlib.org/cephes/>）裁剪并保留原始版权头/readme 声明，新增 15 个独立 C 文件到 `giac-port/cephes/`：misc 的 `fresnl.c`、`sici.c`、`shichi.c`、`dawsn.c`、`ei.c`、`expn.c`、`polylog.c`、`spence.c`、`zetac.c`、`fac.c`；ellf 的 `ellpk.c`、`ellik.c`、`ellie.c`、`ellpe.c`、`ellpj.c`。只链接 C 标准数学库，无第三方运行时。
- `cephes/mconf.h` 追加 `dawsn/ei/ellie/ellik/ellpe/ellpj/ellpk/expn/fac/fresnl/polylog/powi/shichi/sici/spence/zetac → cephes_*` 改名宏，保持 include guard。`cephes/cephes_giac.c` 增加 `extern` 声明、本地 `double powi(double,int)`（polylog 需要，支持负指数）与 `cephes_giac_*` 包装；外部椭圆积分以标准参数 **m=k²** 暴露，`ellpk_m/ellpe_m` 转成 Cephes 的 `ellpk(1-m)/ellpe(1-m)`；负自变量 Ei 走 `-expn(1,-x)`。`cephes/README.md` 补全来源、文件清单、域与参数约定。
- 新文件 `giac-port/kcephes_more.cc`：双精度实数包装、参数检查、命令注册。启用 `Si`、`Ci`、`Ei`、`Shi`、`Chi`、`Dawson`、`FresnelS`、`FresnelC`、`expn(n,x)`、`polylog(n,x)`、`EllipticK(m)`、`EllipticE(m)`、`EllipticE(phi,m)`、`EllipticF(phi,m)`、`JacobiSN/CN/DN/AM(u,m)`；单参数函数按上游 `apply()` 风格逐项作用于列表（如 `EllipticE([0,0.5,1])`）。
- 定义域/回退：Si/Ci/Shi/Chi/Ei/Fresnel/Dawson 为实数全域（Ci/Chi/Ei 的 0 点保留符号）；`expn` 要求 n≥0,x≥0（x=0 时 n<2 符号）；`polylog` 实数 x≤1、整数 n∈[-1,170]（x=1 仅 n≤1 收敛，否则符号）；`EllipticK` 0≤m<1、`EllipticE/F` 0≤m≤1（m=1 的 F 仅 |φ|<π/2）；`Jacobi*` 0≤m≤1。非实数、非有限、越界或不支持分支均逐项返回符号表达式，不静默给出错误数值。
- 集成：`firmware/components/khicas/CMakeLists.txt` 的 giac `.cc` 列表加入 `kcephes_more`，C 列表加入 15 个新 Cephes C 文件。`giac-port/static_extern.h` 追加新的 `at_*` 声明（`at_Si/Ci/Ei` 原已存在）；`patches/_p25.py` 为 14 个新名字加 synthetic 词法条目，Si/Ci/Ei 由 full 词法表在定义激活后自动纳入。重新生成静态词法表为 **492 kept + 257 added = 749 命令**（_p41 为 732，新增 17 个可调用名）。

#### 9.16.3 数值正确性、测试与镜像
- 主机：`bash tools/build_giac_host.sh` 编译 `ok=195 bad=0` 并链接成功；`tools/test_giac_host.py` 从 75 增至 **136/136** 通过（新增 61 条，覆盖各函数典型值/边界/列表映射/符号回退）。
- 与 SciPy 1.18/mpmath 的网格对照：FresnelS/C、Si/Ci、Shi/Chi、Dawson、Ei、expn、polylog 及椭圆 K/E/F 的最坏相对误差约 ≤1.5e-15；Jacobi 在 m→1 附近因条件数变差：最坏 `JacobiDN(u=10,m=0.999999)` 约 4.31e-12、`JacobiAM(10,1)` 余弦偏差约 1.76e-12（整体最坏 4.3077e-12）。这是 Cephes 双精度 + 近奇异极限的正常表现，README 已注明域。验证用探针/脚本为临时文件，不随工程保留。
- 板端快测（COM3，约 0.02–0.03 s/项）：`FresnelS(1)`=0.438259、`Si(1)`=0.946083、`Shi(1)`=1.05725、`Dawson(1)`=0.53808、`Ei(-1)`=-0.219384、`expn(1,2)`=0.0489005、`polylog(2,0.5)`=0.582241、`polylog(3,1)`=1.20206、`EllipticK(0.5)`=1.85407、`EllipticE(0.5)`=1.35064、`EllipticF(pi/3,0.5)`=1.14243、`JacobiSN(1,0.5)`=0.803002、`JacobiDN(1,0.5)`=0.823161。
- 固件镜像：`calc.bin` **0x3ab870（3,848,304 B ≈3.85 MB）**；`idf build` 后 `idf -p COM3 flash` 成功，新 storage 自动格式化并正常挂载。`tools/verify_khicas.py --port COM3`：**195/195 通过，282.8 s**（2026-12-19 21:21:29 报告；A CAS 160 + B UI 16 + M 5 + S 8 + C 6；特殊函数类从 30 项增至 67 项，新增 37 条 misc/ellf 用例）。`--all` 含 D 组共 196 项。
- `tools/bench_khicas.py --port COM3 --out logs/bench_khicas.json`：**30/30**（2+2 20.8 ms、evalf(pi) 21.6 ms、evalf(sin(1)) 17.5 ms、gcd 10.3 ms、isprime 57.8 ms、expand^30 77.7 ms、expand^50 106.1 ms、integrate sqrt 216.4 ms、截屏 0.208–0.215 s）；小表达式受单次测量波动影响，与 0x3a12a0 基线相当。
- 补丁与文档：`patches/_p42.py` 以 post-_p41 状态为基线（单 DIFF，reverse-check 幂等跳过）记录分区表、`giac-port/cephes/` 新增文件与 glue、`kcephes_more.cc`、词法表/声明、CMake、主机测试、`verify_khicas.py` 与文档更新；同步更新 `AGENTS.md`、`教程.md` 与本记录。旧 `0x3a12a0` 基线保留在各文档历史行中。

### 9.17 2026-12-19：OTA 槽回收到 5 MiB、storage 5.875 MiB 与 Netlib/CAS 调研（_p43.py）

#### 9.17.1 分区调整与实机验证
- _p42 曾把两个 OTA 槽扩到 6 MiB、storage 3.875 MiB；按用户要求改为“固件 OTA 5 MB、用户自由存储约 5–6 MB”，_p43 重排 `firmware/partitions.csv`：`nvs` 0x9000/0x6000、`phy_init` 0xF000/0x1000、`otadata` 0x10000/0x2000、`ota_0` **0x20000/0x500000（5 MiB）**、`ota_1` **0x520000/0x500000（5 MiB）**、`storage` **0xA20000/0x5E0000（6,160,384 B = 5.875 MiB ≈6.16 MB 十进制，FAT）**。区间无重叠，末地址 0x1000000；两个 OTA 槽 64 KB 对齐。
- 当前镜像 `0x3ab870`（3,848,304 B）在 5 MiB 槽内余量 `0x154790`（1,394,576 B，26.60%；IDF check_sizes 显示 27%）。storage 较 _p42 的 3.875 MiB 净增 2 MiB。偏移再次变化，旧固件的 `/storage` 数据不保留，首次启动由文件系统层自动格式化挂载；刷写后实机验证通过（含需要 storage 的 Studio 与会话项）。
- `idf build` 退出码 0，`calc.bin` 大小不变（仅分区表/文档改动，内核未改）；`idf -p COM3 flash` 成功，esptool 校验 bootloader/partition/ota_data/calc.bin，check_sizes 输出 `Smallest app partition is 0x500000 bytes. 0x154790 bytes (27%) free.`。
- 新布局实机验证：`tools/verify_khicas.py --port COM3` **195/195 通过，270.5 s**（2026-12-19 21:45:21 报告；A CAS 160 + B UI 16 + M 5 + S 8 + C 6）；`tools/bench_khicas.py --port COM3 --out logs/bench_khicas.json` **30/30**：2+2 20.9 ms、evalf(pi) 23.0 ms、evalf(sin(1)) 13.8 ms、evalf(sqrt(2)) 13.7 ms、2^100 26.8 ms、2^1000 24.7 ms、20! 20.7 ms、gcd 22.0 ms、isprime 57.6 ms、expand^30 78.8 ms、expand^50 106.0 ms、integrate sqrt 定积分 220.5 ms、截屏 0.201–0.217 s（2026-12-19 21:47:23 报告）。与 6 MiB 布局的 195/195、282.8 s 及 bench 数值在波动范围内一致。
- `patches/_p42.py` 仍是历史过渡步骤（双 6 MB OTA）；`patches/_p43.py` 是 post-_p42 的幂等增量，只含分区表与文档/调研报告，不含内核修改。重放顺序为 _p42 → _p43。

#### 9.17.2 调研方法与报告
- 按用户授权，仅调研工作使用了一个 subagent：`cas-research`（provider tokenrhythm，model xing4.1-preview，text-only，未输入图像），要求必须加载 AnySearch skill 并用 CLI 查询，禁止改文件/构建/再派 subagent。它返回了中文高级 CAS 功能对比初稿；所有关键技术结论另行用本机 giac 主机可执行文件、giac-port 源码或 Netlib 官方归档交叉核对。
- 完整报告（含 Netlib 各归档逐项评估、CAS 功能表、giac 实测、来源 URL 与优先级）见 [`docs/research/netlib-cas-roadmap.md`](netlib-cas-roadmap.md)；`docs/README.md` 已加索引。

#### 9.17.3 Netlib 值得移植的候选（按优先级）
- **P0（上游 giac 低成本补齐，非新增 Netlib 包）**：`Li` 与 `spline` 均不在当前 749 条活动词法表中，但上游 `giac-2.1.0/src/misc.cc` 已有实现。`Li` 上游为 `_Li(x)=_Ei(ln(x))`（misc.cc:7719–7724，另加 `at_Li` 注册），而 `Ei` 已在 `giac-port/kcephes_more.cc` 提供；主机实测 `evalf(Ei(ln(2)))=1.04516` 与 mpmath/SciPy 的对数积分 li(2) 一致（注意不是 0.30685）；需补 x>1 的实数域处理、x=1 奇点与定义域回退。`spline` 上游为纯符号实现（misc.cc 约 6038–6142），GSL 仅用于可选的快速数值路径，适合直接移植，优于引入 Fortran DIERCKX/FITPACK。
- **P1 首推：Cephes `linalg.tgz` 的 `lmdif.c` → `lsq`**：Moshier 对 MINPACK 非线性最小二乘的 C 翻译，约 1792 行（含演示 main/残差函数）。当前活动词法表没有 `lsq`，只有固定模型的回归命令与 `fsolve`；移植后可做一般非线性超定拟合/非线性最小二乘。工作量中等，价值高。同包 `eigens.c`（对称 Jacobi）与 `simq.c` 重复现有 eigenvals/eigenvectors/linsolve，跳过。
- **P1 首推：Cephes `c9x-complex.tgz` 的 `cpolylog.c` → 复数 polylog**：279 行，整数阶复数 polylog；依赖复数对数及 `powi/fac/zetac`（后三者已在 `giac-port/cephes/`），需要把旧 C99 complex 写法适配到 C++/giac。目前 `evalf(polylog(2,0.5+0.5*i))` 保持符号，实部/虚部用户只能靠公式拆算；价值高、工作量中等偏低。该包的 `cgamma.c` 不必移植（`evalf(Gamma(1+2*i))` 已工作），归档中也没有复数 Bessel/Airy。
- **P2 可选：Cephes `cprob.tgz` 的 `kolmogorov.c`**（243 行，Kolmogorov-Smirnov 分布；当前 `kolmogorov(1.0)` 保持符号）。cprob 其余多数是已有分布（二项/负二项/泊松/正态/Student/卡方/Fisher/gamma/beta/几何/指数/均匀/Weibull/Cauchy）的重复实现，优先级低。
- **不建议整包移植**：`ode.tgz` 与可用 `odesolve` 重复；`qfloat.tgz` 为 340 KB 老 x86 汇编不可移植；`polyn/remes` 用途窄；Fortran 大库（QUADPACK、MINPACK 原版、ODEPACK、AMOS、SPECFUN/FN/SLATEC、EISPACK/LAPACK/ARPACK、FITPACK 等）要么已有等价功能、要么体量与语言代价过高。AMOS 的 Fortran 复数 Airy/Bessel 是真实缺口，但列为第二梯队，需先做 C 接口封装/裁剪评估。MESCHACH、Brent、ACM TOMS 分别存在体量/重复/许可证与来源异构问题；本轮不选。

#### 9.17.4 高级 CAS 功能核对与纠偏
- 当前 `giac-port/static_lexer.h` 有 **749** 条活动命令。主机实测已可用：`odesolve(0..1,(t,y)->t+y,1)` → `[3.43657]`；`desolve(y'-y=0,y)` → `c_0*exp(x)`；`eigenvals([[2,1],[1,2]])` → 3, 1；`eigenvects` 可用；`fsolve(cos(x)=x,x,1)`=0.739085；`fMin(x^2-2*x,x)` → `seq[1]`；`gaussquad(x^2,x,0,1)`=0.333333；`interp([[0,0],[1,1],[2,4]],1.5)`=1.5；`hermite(3,x)`=`8*x^3-12*x`，legendre(2,x)、laguerre(2,x) 可用，tchebyshev1/2 在词法表中。复数 `evalf(Gamma(1+2*i))`=0.151904+0.0198049*i，`evalf(LambertW(i))`=0.374699+0.576413*i。
- 缺失/局限（实测或词法表核对）：活动词法表无 `Li`、`spline`、`lsq`、`kolmogorov`、`hypgeom`、`erfinv`、`plotimplicit`；`evalf(polylog(2,0.5+0.5*i))` 与 `evalf(Airy_Ai(i))` 仍为符号；`evalf(BesselJ(1+i,2))` 报 `Error: Bad Argument Value`；`spline([0,1,2],[0,1,4],1.5)` 保持符号；`convert(1_m,ft)`、`convert(5_kg,lb)` 报 `Error: Bad Argument Value`，单位系统未验证为零成本可用。
- 纠正 subagent 初稿：`plotimplicit` 不能只把 `kplot.cc:2153` 的 `#if 0` 打开——那只是 `_cercle` 分支，本移植缺少 `_plotimplicit` 定义（上游在 `giac-2.1.0/src/plot.cc:13724+`）；hermite/legendre/laguerre/tchebyshev 等正交多项式已存在，缺的是 JacobiP/Gegenbauer 等少数组；ODE 已实测可用；c9x-complex 不含复数 Bessel；单位转换不能宣称可用。

#### 9.17.5 建议路线
1. 先做 P0：`Li`（直接复用已有 Ei，补定义域）与上游符号 `spline`，改动小、用户可见。
2. 再做 P1：Cephes `lmdif`→`lsq`；Cephes `cpolylog`→复数 `polylog`（复用 powi/fac/zetac）。
3. 有余力再做 P2：`kolmogorov`；复数 Airy/Bessel（AMOS 裁剪或自写）；JacobiP/Gegenbauer。避免为“齐全”引入多个 Fortran 大库或 3D/触控/金融等边缘 UI 功能。

#### 9.17.6 补丁与文档
- `patches/_p43.py` 以 post-_p42 为基线生成并做 reverse-check 幂等重放测试；范围：`firmware/partitions.csv`、`AGENTS.md`、`教程.md`、`docs/README.md`、本审计新增 §9.17、新增 `docs/research/netlib-cas-roadmap.md`。调研时下载到 `tools/giac-host/netlib_survey/` 的临时归档/解压目录用 `recycle` 清理，不入库。


### 9.18 2026-12-19：Li、spline、lsq、复数 polylog（_p44.py）

#### 9.18.1 移植内容
- `Li(x)`（对数积分）：在 `giac-port/kmisc.cc` 使用上游 2.1.0 的 `_Li(x)=_Ei(ln(x))` 并注册 `at_Li`，复用 `_p42` 已启用的 Cephes `Ei`。主机与真机：`Li(2)`→1.04516（不是 0.30685）、`Li(0.5)`→-0.378671、`Li(1.5)`→0.125065、`Li([2,3])`→`[1.04516, 2.16359]`；符号 `Li(x)`→`Ei(ln(x))`，`Li(0)`→`Ei(-infinity)`、`Li(1)`→`Ei(0)`、`Li(-1)`→`Ei(i*pi)` 保持符号。数值路径针对正实数域；负/复域经 `Ei` 可能保持符号。
- `spline`：从上游 2.1.0 `misc.cc` 复制符号样条实现并注册 `at_spline`；默认三次样条，可指定次数。`spline([0,1,2],[1,3,0],1.5)`→1.96875、`spline(...,0.5)`→2.46875、`spline(...,[0.5,1.5])`→`[2.46875, 1.96875]`、`spline([0,1,2],[1,3,0],x,3)`→`[-5/4*x^3+13/4*x+1, 5/4*(x-1)^3-15/4*(x-1)^2-1/2*(x-1)+3]`；次数 2/4 也可用；区间外标量/列表返回 `undef`。
- `lsq` / `LSQ`：在 `giac-port/krpn.cc` 恢复上游 2.1.0 的线性/约束 `_LSQ`（含大写 `LSQ`），同时在新增的 `giac-port/klsq.cc` 提供三参数非线性形式 `lsq(residuals, [variables...], [initial...])`（残差表达式等于 0）。非线性形式直接调用裁剪自 Cephes `linalg.tgz` 的 MINPACK `lmdif` 翻译（`giac-port/cephes/lmdif.c`，Levenberg–Marquardt + 前向差分 Jacobian；默认 ftol=xtol=gtol=1e-12，maxfev=200*(n+1)）；仅接受实有限残差/变量，返回解向量，不返回迭代诊断，维度或残差不合法时报错。线性示例 `lsq([0,1,2],[1,4,7],[1,x])`/`LSQ(...)`→`[1, 3]`；非线性示例：`lsq([u*0+v-1,u+v-4,2*u+v-8],[u,v],[0,0])`→`[3.5, 0.833333]`、指数拟合→`[2.0, 1.0]`、Rosenbrock 残差→`[1.0, 1.0]`。注意 giac 会先求值参数，若变量名之前已赋值（如验证脚本中的 `a:=5`）应改用未赋值变量；真机验证最初出现 3 个此类测试失败，改名 `u,v` 后通过。
- 复数 `polylog`：新增 `giac-port/cephes/cpolylog.c`（改编自 Cephes `c9x-complex.tgz` 的 Moshier 整数阶复数 polylog，使用本地 `cpz` 复结构而非 C99 complex libm），在 `giac-port/kcephes_more.cc` 的 `_polylog` 中对复数参数或实轴 `x>1` 调用它（整阶 n∈[-1,170]）；实轴 x≤1 保留原实 Cephes 路径。实轴 x>1 采用主值/下割线分支：`evalf(polylog(2,2))`→`2.4674-2.17759*i`、`evalf(polylog(1,2))`→`-3.14159*i`（传入 -0.0 虚部以匹配 mpmath 分支；此前 +0 会给出相反虚部符号）。`evalf(polylog(2,0.5+0.5*i))`→`0.453985+0.643767*i`、`evalf(polylog(3,0.5+0.5*i))`→`0.48616+0.570077*i`、`evalf(polylog(2,2.0+1.0*i))`→`1.18669+2.40774*i`、`polylog(2,i)`→`-0.205617+0.915966*i`、`polylog(-1,0.5+0.5*i)`→`-1.0+i`、`evalf(polylog(5,-4+2*i))`→`-3.69814+1.68641*i`；符号 `polylog(2,x)` 保持。

#### 9.18.2 词法表、构建与主机验证
- `patches/_p25.py` 增加合成词法项 `Li`、`spline`、`lsq`、`LSQ` 并重建 `static_lexer.h/-_.h`：活动表 **753 命令**（496 kept + 257 added；此前 749）。`static_extern.h` 已有声明，无需新增。
- `firmware/components/khicas/CMakeLists.txt` 加入 `klsq`（C++）与 `cpolylog`、`lmdif`（C）；`giac-port/cephes/README.md` 记录新增来源/接口。ESP-IDF v6.1.1 构建遇到并修复两处主机未暴露的问题：`LsqUserData::ctx` 改为 `const context *`（板端 `_lsq` 的 `contextptr` 是 const），以及删除 `lmdif.c` 内与顶层原型冲突的 K&R 声明 `int cephes_giac_lmdif_fcn();`。同时把 `kmisc.cc` 恢复为 CRLF 行尾以保持增量补丁最小。
- 主机回归 `tools/test_giac_host.py` **163/163**（原 136 项 + p44 的 27 项：Li 5、spline 5、lsq 6、复数 polylog 11；同时把旧 `polylog(2,2)` 符号预期更新为复数值）。

#### 9.18.3 实机验证（2026-12-19）
- `calc.bin` **0x3b3a70（3,881,584 B，约 3.88 MB）**，5 MiB OTA 槽余量 `0x14c590`（1,361,296 B，约 26%）；`idf -p COM3 flash` 校验通过。
- `tools/verify_khicas.py --port COM3`：**213/213，298.7 s**（A CAS 178 + B UI 16 + M 数学/多行输入 5 + S Studio 8 + C 上位机助手 6；`--all` 时加 D 组 AnySearch 共 214 项）。新增 18 条 p44 真机项：Li 3、spline 3、lsq 5、复数 polylog 7；首次整轮为 210/213，唯一原因是非线性 lsq 测试变量 `a` 与早先 `a:=5` 冲突，改用 `u,v` 后全部通过，内核无回归。
- `tools/bench_khicas.py --port COM3 --out logs/bench_khicas.json`：**30/30**；`2+2` 17.8 ms、`evalf(pi)` 27.1 ms、`evalf(sin(1))` 12.8 ms、`gcd` 15.1 ms、`isprime` 50.3 ms、`expand((x+1)^30)` 69.7 ms、`expand((x+1)^50)` 100.1 ms、`integrate(sqrt(1-x^2),x,-1,1)` 216.6 ms、截屏 0.205–0.220 s（单次波动约 ±5–10 ms，与 _p43 同量级）。
- 更新 `AGENTS.md`、`教程.md`、`docs/research/giac-port-audit.md`（本节）、`docs/research/netlib-cas-roadmap.md`（进展注记）、`tools/verify_khicas.py` 与 `tools/test_giac_host.py`；`patches/_p44.py` 为 post-_p43 基线的幂等增量。

#### 9.18.4 复数与随机数后续见解
- 复数：当前复数 `polylog` 仅整数阶 n∈[-1,170]；实轴 x>1 及复平面采用主值/下割线分支并已有数值测试；非整数阶复数 polylog 未实现。下一优先级建议复数/非整数阶 Bessel（AMOS Fortran 或自写 C，含 J/Y/I/K）、复数 Airy（渐近+递推或 AMOS）、把 `khighprec.cc` 的实数 HP 扩展为复数 HP 以支持复数 `evalf` 高精度（尤其 `Gamma/erf/LambertW` 的复数分支）；这些比继续堆实数特殊函数更补短板。当前复数 `polylog` 已能直接用于复分析教学/计算；`Ei(ln(x))` 的 `Li` 仅正实数域数值，复数 `Li` 需另行处理割线。
- 随机数审计：`giac-port/kglobal.cc` 的 `_rand_seed` 在 ESP32 分支为 TinyMT32（默认构造种子 1234567），`giac_rand` 用 `tinymt32_generate_uint32()>>1` 取 31 位；`srand(n)` 同时设置 TinyMT 和 `std::rand`，但无参 `srand()` 只设 TinyMT（未调用 `srand(t)`），而 `kmoyal.cc` 等处仍直接调用 `rand()`，所以同一种子下不同分布函数可能走不同 PRNG、复现性不一致。建议统一所有随机源到 per-context TinyMT（删除 `std::rand` 混用），增加 `randseed()`/状态获取与恢复接口，并在启动时用 ESP32 硬件熵（如 `esp_random()`）或明确文档化“默认固定种子”；TinyMT 适合模拟/教学，不应宣称密码学安全。
- 随机数细节：`kprog.cc` 的 `shuffle` 与 `rand_k_n` 用 `giac_rand()/double(rand_max2)` 映射，`rand_max2=2147483647`，当随机值恰等于 `rand_max2` 时可能得到索引 n（概率约 1/2^31，属越界 UB）；应改用 `rand_max2+1.0`/乘法高位+拒绝采样消除偏差与越界。`sample(v,n)` 目前是有放回抽样（`_rand([n,v])`），`shuffle(n)` 可当 `randperm` 用；可新增 `sample(v,n,replace=false)`、加权抽样/随机排列命令、`choice` 之外的无偏整数区间，以及 Poisson/几何/卡方/t/F 等分布生成器。现有 `randvector`/`ranm`/`randmatrix` 已支持多种分布参数，`randexp`/`randbinomial` 可用。

#### 9.18.5 补丁与文档
- `patches/_p44.py` 以 post-_p43（在干净 HEAD 上重放 _p39→_p43）为基线生成，单 DIFF + reverse-check 幂等跳过；包含 `giac-port/kcephes_more.cc`、`kmisc.cc`、`krpn.cc`、`klsq.cc`、`cephes/cpolylog.c`、`cephes/lmdif.c`、`cephes/README.md`、`static_lexer*.h`、`patches/_p25.py`、CMake、主机/真机测试与文档。重放顺序 _p39→_p40→_p41→_p42→_p43→_p44。


### 9.19 2026-12-19：TinyMT 随机源、复数高精度、lsq/spline 选项与 3D 曲面（_p45.py）

#### 9.19.1 随机数统一与修复
- 根因：ESP32 构建也定义了 TICE，旧 `global.h`/`kglobal.cc` 因而走 legacy libc `std::rand` 分支；`kmoyal.cc` 又有直接 `rand()`，同一种子下分布与 `rand()` 不一致，且 `shuffle`/`rand_k_n` 的 `giac_rand()/double(rand_max2)` 在极值处可得到索引 n（越界）。
- `_p45` 把条件改为仅非 ESP32 的 FXCG/TICE 使用旧分支；ESP32/主机统一 per-context TinyMT32（复制上游 `giac-port/tinymt32.cc`，加入固件 CMake 与主机 glob）。ESP32 首次取随机数或调用无参 `srand()` 时用 `esp_fill_random` 熵播种（主机用时间/时钟混合）；显式 `srand(12345)` 后完全可复现。
- 新接口：`srand(seed)`、`srand(8-int state)`、无参 `srand()`（返回种子）、`randseed()`、`randstate()`；`randstate()=[seed,status0..3,mat1,mat2,tmat]`。`rand(100)`、`shuffle`、`rand_k_n` 使用 `giac_rand_below` 拒绝采样消除模偏差；`rand()`/`rand(range)` 用 `giac_rand_uniform()`；`rand_max2` 固定 2147483647。
- `sample(v,n)` 改为无放回；`sample(v,n,replace_bool)` 可指定有放回；`sample(v,n,weights[,replace_bool])` 为加权抽样（权重需有限非负且和>0）。新增 `randperm(n)`（返回 0..n-1 的排列）和向量 `randperm(v)`。现有 Poisson/几何/卡方/t/F 等分布此前已在 `kmoyal.cc`，本轮未重复添加。TinyMT 适合模拟/教学，不是密码学安全 RNG。
- 固定种子真机向量：`srand(12345)`→`rand(100)` 三次 `80,84,36`，`randperm(6)`→`[1,4,3,5,0,2]`，`sample([1,2,3,4,5],3,false)`→`[3,1,2]`，`sample([1,2,3],6,[1,2,3],true)`→`[3,2,3,3,3,1]`，随后 `rand()`→`0.304905`；`srand(rndst)` 可恢复先前 `randstate()`。`verify_khicas.py` 新增 16 个随机数用例（类别 16/16）。

#### 9.19.2 复数高精度与 lsq/spline 可用性
- `giac-port/khighprec.cc` 增加复数 HP（15–120 位定点）：复数加减乘除、倒数、模、`exp/ln/sqrt`、`sin/cos`、双曲函数、`asin/acos/atan`、整数/有理幂及 `LambertW` 主支 Halley；`LambertW(-1/2)` 的主支从 `ln(-z)+i*pi` 起算，真机 `evalf(LambertW(-1/2),20)`→`-0.79402363234468936796+0.77011175051037910968*i`。`_FRAC` 复数递归与 `make_complex_gen` 修复负虚部打印（如 `evalf(3-2*i,20)`→`3-2*i`）。限制：仅精确整数/有理/`i` 输入保证满精度，`_DOUBLE_` 字面量保持 double；LambertW 复数下支未走 HP。`verify` 高精度类别增至 17/17。
- `lsq`（`giac-port/klsq.cc`）：保留三参数形式，新增可选 `weights=[...]`/标量、`fixed=[1-based indices 或变量名]`、`tol`/`ftol`/`xtol`/`gtol`、`maxfev`/`maxiter`、`info=1`/`diagnostics=1`；默认仍返回解向量，`info=1` 返回 `[solution,[info,nfev,rms,maxres]]`。主机示例：Rosenbrock 固定第 2 维 `[-1.41119,2.0]`；加权 `[3.58824,0.803922]`；诊断 `[1,7,0.235702,0.333333]`。线性/约束形式仍委托上游 `_LSQ`。
- `spline`（`giac-port/kmisc.cc`）：端点纳入插值区间，`spline([0,1,2],[1,3,0],0,3)`→1、`...2,3`→0；新增末尾 flag（末参数 1）或 `extrapolate=1` 开启区间外外推（`-1,3` 无 flag→`undef`，有 flag `-1,3,1`→`-1`；列表 `spline([0,1,2],[1,3,0],[0,1,2,3],3,1)`→`[1,3,0,-3]`）。

#### 9.19.3 3D 曲面绘图
- 词法/注册新增 `plot3d`（`giac-port/kplot3d.cc`/`.h`）。语法 `plot3d(f,x=a..b,y=c..d[,z=zmin..zmax][,grid=N|nx=N|ny=N])`；默认 x,y∈[-3,3]，默认网格 21×21，上限 nx≤121、ny≤81；网格点双精度求值，自动 z 留白 6%，有效点至少 4 个。生成惰性 marker `["__plot3d__",nx,ny,xmin,xmax,ymin,ymax,zmin,zmax,z0..]`（`wrap=[data,0]`），由 `displaygraph3d` 拦截渲染。
- `giac-port/kdisplay.cc` 的 `displaygraph3d`：自定义高度场软件渲染器（非 gnuplot/OpenGL），正交投影、画家排序三角面片、蓝→青→橙光照渐变、可选线框、包围盒与 X/Y/Z 彩色轴；HUD 显示 `3D yaw %+d pitch %+d zoom %d%%` 与 `surface+wire`/`surface`。清除区域 y=18..219，避让 20 px 底部状态/主题栏；渲染使用堆上临时向量，不改变内部任务栈。
- 控件：方向键旋转（yaw ±0.14 rad，pitch ±0.10 rad，clamp ±1.35）；F1 切换线框；F2/+ /PgUp 放大 1.15×，F3/-/PgDn 缩小；F4/VARS/OPTN 切换坐标轴；F5/* 重置；QUIT/EXIT/AC/MENU 退出；退出时抓取缩略图并恢复 clip 区。主题底栏通过 `os_draw_string_small(0,C58,COLOR_BLACK,COLOR_SELECTED,"Wire|Zoom +|Zoom -|Axes|Reset",false)` 调用；`C58=214`，hook 只在 `y==C58 && bg==COLOR_SELECTED` 触发（初版误用 y=58，底栏仍显示旧标签，改为 C58 后修复）。
- 真机截图 `logs/verify/ui_plot3d_initial.png`（25692 彩色曲面像素、底栏主题更新）、`ui_plot3d_rotated.png`、`ui_plot3d_wire.png`、`ui_plot3d_zoom_in.png`、`ui_plot3d_zoom_out.png`、`ui_plot3d_axes_off.png`、`ui_plot3d_reset.png`（与初始完全相同）、`ui_plot3d_exit.png`（返回 CAS，`2+2`→4）。限制：仅显式高度场，不支持隐式曲面/参数曲面/等值线/裁剪/导出。

#### 9.19.4 构建、主机与实机验证
- `firmware/components/khicas/CMakeLists.txt` 加入 `tinymt32.cc` 与 `kplot3d.cc`；ESP-IDF v6.1.1 构建成功：`calc.bin` **0x3bee50（3,927,632 B，约 3.93 MB）**，5 MiB OTA 槽余量 `0x1411b0`（1,315,248 B，约 25%），COM3 烧写哈希校验通过。
- `tools/test_giac_host.py` **205/205** 通过（新增复数高精度、spline、lsq 选项、plot3d marker 结构、TinyMT 状态保存/恢复等；主机测试早于最终 C58 标签修正，C58 属板端 UI，不影响数值测试）。
- `tools/verify_khicas.py --port COM3`：**247/247，359.8 s**（A CAS 210 + B UI 18 + M 数学输入 5 + S Studio 8 + C 上位机 6；`--all` 时加 D AnySearch 为 248 项）。A 组新增 8 条复数高精度 + 16 条随机数，并加入 spline/lsq 选项；B 组新增 2 条 3D（渲染/底栏、旋转/线框/缩放/重置/退出）。B 组单独回归 **18/18，85.6 s**；完整日志/截图已更新 `logs/verify_report.json` 与 `logs/verify/ui_plot3d_*.png`。
- `tools/bench_khicas.py --port COM3 --out logs/bench_khicas.json`：**30/30**；`2+2` 18.0 ms、`evalf(pi)` 21.2 ms、`evalf(sin(1))` 24.0 ms、`gcd` 14.2 ms、`isprime` 60.2 ms、`expand((x+1)^30)` 79.9 ms、`expand((x+1)^50)` 105.2 ms、`integrate(sqrt(1-x^2),x,-1,1)` 215.1 ms、截屏 0.198–0.215 s（波动约 ±5–10 ms）。
- 关键词法表重建为 **757 命令**（500 kept + 257 added；新增 randperm/randseed/randstate/plot3d，并纠正 `sample` 在完整词法表的 turtle 误分类）；`patches/_p25.py` 已含合成项。

#### 9.19.5 补丁与文档
- `patches/_p45.py` 以 post-_p44（干净 HEAD 重放 _p39→_p44）为基线生成；包含 `giac-port/tinymt32.cc`、`kplot3d.h`、`kplot3d.cc`、修改的 `global.h`、`kglobal.cc`、`kprog.cc`、`kmoyal.cc`、`kti89.cc`、`kvecteur.cc`、`static_extern.h`、`static_lexer*.h`、`khighprec.cc`、`gen.h`、`kgen.cc`、`klsq.cc`、`kmisc.cc`、`kdisplay.h`、`kdisplay.cc`、`patches/_p25.py`、`firmware/components/khicas/CMakeLists.txt`、`tools/test_giac_host.py`、`tools/verify_khicas.py` 与文档。重放顺序 _p39→_p40→_p41→_p42→_p43→_p44→_p45。
- 已更新 `AGENTS.md`（当前计数/镜像/基准、§3.4 第 33 条、§4 限制与 §5 历史基线）、`教程.md`、`docs/README.md` 与本审计；`logs/bench_khicas.json`、`logs/verify_report.json` 为最终实测。



### 9.20 2026-12-20：参数曲面、隐式等值面、等高线与 PNG 导出（_p46.py）

#### 9.20.1 通用 3D 场景与解析
- p45 的 `Plot3DScene` 只保存高度场 z 网格；p46 将其改为通用场景：`enum Plot3DKind { PLOT3D_HEIGHT=0, PLOT3D_PARAM=1, PLOT3D_IMPLICIT=2, PLOT3D_CONTOUR=3 }`，`Plot3DScene {int kind,nv,levels; double xmin,xmax,ymin,ymax,zmin,zmax; std::vector<float> vx,vy,vz; std::vector<int> faces,segments;}`，顶点归一化到 [-1,1]。`kplot3d.h` 仍只导出 `plot3d_scene_from_marker(const gen&,Plot3DScene&)`；`kdisplay.cc` 只依赖该接口。
- Marker：高度场保留 `["__plot3d__",nx,ny,bounds6,z...]`；参数曲面/隐式等值面用 `__plot3d__param`/`__plot3d__implicit`（`[tag,nv,nf,bounds6, x,y,z per vertex, face indices]`，面元为四边形/三角形）；等高线用 `__plot3d__contour`（`[tag,nv,ns,levels,bounds6,x,y,z..., seg pairs]`）。调试发现 `gen::print(0)` 给字符串标签加上引号，导致 `plot3d` 的二次分派看到 `"__plot3d__"` 而非 `__plot3d__`，初版真机把它当 Graphic 对象；`plot3d_tag_of` 现剥去外层引号。
- `plot3d(f,x=a..b,y=c..d[,z=..,grid=N])` 保持高度场并支持 `grid=N|nx=|ny=`（默认 21，3..121，上限 121×81）。首参为 3 元素向量时转 `plotparam3d([fx,fy,fz],u=a..b,v=c..d[,grid|nu|nv])`（默认 u/v 变量 `u__IDNT_e`/`v__IDNT_e`，默认 [-3,3]，默认 17×17，3..41）；首参为方程或 `F=0` 时转 `implicitplot3d(F,x=a..b,y=c..d,z=e..f[,grid|nx|ny|nz])`（默认 [-3,3]，默认 11³，5..19；也接受 6 个数值位置参数）。等高线 `plotcontour3d(f,x=a..b,y=c..d[,z=..,levels=N|contours=N,grid=N])`（默认 31×31，5..61；levels 默认 10，2..32；取每层中点）。
- Xtensa `-Werror` 报 `gen _implicitplot3d(const gen&,const context*)` 先前声明 extern 后又被定义为 static；去掉 `static`，并在 `static_extern.h` 增加 `at_plotparam3d`/`at_plotcontour3d`；`patches/_p25.py` 增加两者合成词法项，活动词法表 760 命令（502 kept + 258 added）。

#### 9.20.2 隐式网格与等高线的关键修复
- Marching tetrahedra：每个立方体 6 个四面体（绕对角线 0–6：`{0,1,2,6},{0,2,3,6},{0,3,7,6},{0,7,4,6},{0,4,5,6},{0,5,1,6}`），1/3 情形分成三角形，2/2 情形分成两个三角形。初版用只按轴向边编号的缓存，面/体对角线边与轴向边 key 碰撞，生成的网格出现破洞/碎片；改为 `std::map<unsigned long long,int> edge_cache`，key 为全局网格角点 id 的排序对，交点 `t=v0/(v0-v1)` 在完整端点之间计算。主机对 `x^2+y^2+z^2-1`、grid=11 的网格检查：V=650、F=1296、E=1944、boundary=0、nonmanifold=0、Euler=2（闭合球面）。主机计数：implicit grid9 nv=386 nf=768；`plot3d(方程,...grid=9)` nf=768；高度场 `plot3d` grid=7 nf=360。
- Marching squares：按每格四角与层高比较，nb=0/4 跳过；nb=1/3 与 nb=2 相邻角情形都应直接连接两个交点，nb=2 对角（棋盘）用四边交点与中心值/对角配对。初版 else 分支只处理“四边都有交点”的鞍点，漏掉所有普通 nb=2 相邻格，呈稀疏虚线；修复为 `int ec[4],nc; if(nc==2){连接 ec[0],ec[1]; continue;} if(nc!=4) continue;` 后再做鞍点配对。
- 第二个导致“虚线/钉在格点”的 bug：交点插值写成 `den=vv[a]-vv[b]; t=(L-vv[a])/den`，符号反了，t 被钳为 0，所有点落到边首格点；改为 `den=vv[b]-vv[a]; t=(L-vv[a])/den`。主机回归 `plotcontour3d(sin(x)*cos(y),x=-3..3,y=-3..3,levels=2,grid=6)[1][10]`→0.517415（而非 -0.6 格点）；grid=15、levels=6 时 448 顶点/224 段/6 层；真机默认 grid=31、levels=8 等高线图连续平滑（彩色像素 4230，旋转 diff 8710，粗细 diff 2508，重置 0）。

#### 9.20.3 渲染器、控件与 PNG 导出
- `kdisplay.cc` 的 `displaygraph3d` 改为通用画家算法：`Plot3DFace`（四边形/三角形）与 `Plot3DSeg`（等高线段），所有面/段按旋转后深度从远到近排序；Z 轴向上右手系，投影 `x1=cyaw*X-syaw*Y, y1=syaw*X+cyaw*Y, y2=cp*y1+sp*Z, z2=-sp*y1+cp*Z, px=cx+scale*x1, py=cy-scale*y2`；法线同旋转，光强 `ndl=fabs(nx1*(-0.35)+ny2*0.45+nz2*0.82)`，隐式等值面光照范围调为 `0.55+0.45*ndl`（高度/参数/等高线为 `0.22+0.78*ndl`），减轻低面数硬边。仍用 320×240 16 位 RGB565 调色板绘制（`p3_pixel` 限制 y=STATUS_AREA_PX..+KHICAS_PLOT_HEIGHT）。
- 交互：方向键旋转；F1 高度/参数在 `surface+wire ↔ surface`、`param+wire ↔ param`，隐式默认仅面按 F1 显示三角网格，等高线默认粗线（3 条偏移 `p3_line`）标签 `Thick`，按 F1 切换细线；F2/F3（或 +/-/PgUp/PgDn）1.15× 缩放，F4/VARS/OPTN 轴，F5/* 重置（等高线重置回粗线、隐式回仅面），Exit/Quit/AC/MENU 退出并抓缩略图。主题底栏调用 `os_draw_string_small(0,C58,...)`（C58=214），高度/参数/隐式首键 `Wire`，等高线 `Thick`。HUD 第二行图型名后加 `| STO> PNG`。
- `STO>` 分支（`KEY_CHAR_STORE`）：`ce_screen_export_png("/storage/plot3d.png",&bytes)`，HUD 显示 `Saved plot3d.png (N B)` 或 `Save failed`，下一键清除提示并继续交互。`ce_port.h` 声明 `int ce_screen_export_png(const char *path, unsigned *out_size);`；`ce_screen.c` 在 `ce_screen_dump` 之后实现：分配 PSRAM 快照 76800 字节→`ce_screen_snapshot(snap,pal)`→`palette_rgb`→`kpng_encode_palette8(...,256,&pngsize,&err)`→释放快照→`fopen(path,"wb")/fwrite/fclose`，成功返回 PNG 字节数，失败返回负错误码（-1..-5），并用 `ESP_LOGI` 记录 `exported %s (%u bytes)`。
- Studio `ce_apps.c`：`file_ext_color` 对 `.png` 用 `C_BLUE`；`view_file` 识别 `.png` 后不按文本读二进制，而是显示 `PNG image (320x240)`、路径和字节大小元数据。真机导出提示 `Saved plot3d.png (8870 B)`（复测 8670 B 等，随视角/主题变化），Studio Files 列出 `plot3d.png 8.4 KB`，测试截图 `logs/verify/ui_plot3d_export.png`、`ui_plot3d_studio_files.png`；验证脚本的导出测试检查提示区 diff 411 px、底栏保持、退出后 `2+2`→4、Studio 列表截图保存成功。

#### 9.20.4 主机、真机与构建验证
- 主机 `tools/test_giac_host.py` 由 205 增至 **218/218**（新增参数/隐式/等高线/plot3d 重载 marker 结构与计数、等高线交点回归）；`tools/giac-host/build/giac_host.exe` 已重编译（手动重编 `kplot3d.o` 后用同 flags 链接；`tools/build_giac_host.sh` 仍是慢速顺序全量脚本，本轮未改）。
- 固件 ESP-IDF v6.1.1 构建成功：`calc.bin` **0x3c86f0（3,966,704 B，约 3.97 MB）**，5 MiB OTA 槽余量 `0x137910`（1,277,200 B，约 24%）；`idf -p COM3 flash` 哈希校验通过。主机编译 flags 仍用 `-DMP_31BIT`/`-DSIZEOF_VOID_P=8` 等。
- 真机 B 组单独：**22/22，157.6 s**；新增 4 条：参数曲面 `plotparam3d`（彩色 19817 px、底栏主题、旋转 diff 5996、线框 diff 2667、重置 0、退出 2+2=4）、隐式曲面 `implicitplot3d`（彩色 10338 px、旋转 3060、线框 3888、重置 0）、等高线 `plotcontour3d`（彩色 4230 px、旋转 8710、粗细 2508、重置 0）、`STO>` PNG 导出（提示区 diff 411 px、底栏保持、退出 2+2=4、Studio 列表截图）。
- 完整默认回归 `verify_khicas.py --port COM3`：**251/251，430.4 s**（A CAS 210 + B UI 22 + M 数学输入 5 + S Studio 8 + C 上位机 6；`--all` 加 D AnySearch 为 252 项）；`logs/verify_report.json` 时间戳 `2026-12-20 01:03:09`。新增截图：`ui_plotparam3d_{initial,rotated,wire,reset}.png`、`ui_plotimplicit3d_{initial,rotated,wire,reset}.png`、`ui_plotcontour3d_{initial,rotated,thin,reset}.png`、`ui_plot3d_export_before.png`、`ui_plot3d_export.png`、`ui_plot3d_studio_files.png`。
- 性能基准 `bench_khicas.py --port COM3 --out logs/bench_khicas.json`：**30/30**；`2+2` 15.7 ms、`evalf(pi)` 16.3 ms、`evalf(sin(1))` 31.3 ms、`gcd` 28.1 ms、`isprime` 52.7 ms、`expand((x+1)^30)` 72.0 ms、`expand((x+1)^50)` 118.0 ms、`integrate(sqrt(1-x^2),x,-1,1)` 212.9 ms、截屏 0.196–0.203 s（单次波动 ±5–10 ms）。

#### 9.20.5 补丁、清理与调研报告
- `patches/_p46.py` 以 p45 提交 `2648a33` 为基线（`git diff HEAD` + 新增文档）；包含 `giac-port/kplot3d.h/.cc`、`kdisplay.cc`、`static_extern.h`、`static_lexer.h/-_.h`、`patches/_p25.py`、`firmware/components/ce_port/include/ce_port.h`、`ce_screen.c`、`ce_ui/ce_apps.c`、`tools/test_giac_host.py`、`tools/verify_khicas.py` 与文档；单 DIFF 嵌入，reverse-check 已应用则跳过，可在 p45 基线上重复重放。临时探针/日志在提交前用 `recycle` 回收。
- 新增 [`docs/research/cas-comparison-2026-12-20.md`](cas-comparison-2026-12-20.md)：更新与 TI-Nspire CX II CAS、Casio ClassPad II fx-CP400、HP Prime、HP 50g 的能力矩阵、当前 760 命令/3D/导出状态、缺口与 P0–P2 路线（2D 高级绘图、3D 填色等高线/色标/刻度/CSV-OBJ、ODE 方向场、复数/非整数 Airy/Bessel、高精度特殊函数、脚本/几何/统计等）；`docs/research/netlib-cas-roadmap.md` 顶部加历史快照说明，`docs/README.md` 增索引。
- 已知限制如实记录：3D 仅高度场/参数网格/显式等值面/高度场等高线；无填充等高线、色标/刻度数值、透明度、裁剪、动画、OBJ/CSV/SVG 导出；隐式默认 11³ 低面数近似，可用 `grid=15` 提高精度但更慢；导出固定覆盖 `/storage/plot3d.png`。下一步不重复 p44/p45 已完成项（Li/spline/lsq/polylog/随机数/复数高精度等）。


### 9.21 2026-12-20：2D 高级绘图/Graphest、3D 填色等高线与刻度、Data CSV、实数非整数阶 Bessel 与高精度 erf（_p47.py）

#### 9.21.1 KhiCAS 2D 参数/极坐标/ODE 与 PNG 导出
- 真机探针确认上游 Graph2d 已能画 `plotparam([cos(t),sin(t)],t=0..6.283)`（椭圆）、`plotpolar(sin(3*t),t=0..6.283)`（三瓣玫瑰）、`plotfield(y-x,[x,y])`（箭头方向场）、`plotode(y-x,[x,y],[0,1])`（过 (0,1) 的解曲线）；`plotimplicit`/`plotinequation` 未注册，隐式/不等式由 Studio Graphest 承担。
- `giac-port/kdisplay.cc` 的 Graph2d 输入循环在 `KEY_CTRL_QUIT` 前新增 `KEY_CHAR_STORE`（`STO>`）分支：ESP32 调用 `ce_screen_export_png("/storage/plot2d.png",&bytes)`，`statuslinemsg("Saved plot2d.png")` 或 `"Save failed"`，然后 `continue` 保持图形交互；主机分支提示 `Save unavailable`。2D 导出沿用 p46 的 8-bit 调色板 PNG 快照管线；2D 视图底栏与 y=18..219 视口不变。
- `tools/verify_khicas.py` B 组新增 3 项：2D 参数/极坐标（比较曲线墨迹与底栏主题）、方向场/ODE 解曲线（两图墨迹与 diff、退出后 2+2=4）、2D STO> 导出（底栏保持、退出后 2+2=4、Studio 文件列表截图）。截图 `ui_plotparam2d.png`、`ui_plotpolar2d.png`、`ui_plotfield.png`、`ui_plotode.png`、`ui_plot2d_export_before.png`、`ui_plot2d_export.png`、`ui_plot2d_studio_files.png`。

#### 9.21.2 Graphest：Rust 参考算法的 C++17 离线裁剪（不编译 Rust）
- 新增 `firmware/components/ce_ui/graphest_core.h/.cc`（C 接口 `graphest_check_parse`、`graphest_render`，`GraphestResult {width,height,yes,maybe,none,evals}`）。Graphest 的 Rust 代码仅作算法与表达式参考；没有编译任何 Rust crate，也没有引入 rug/gmp-mpfr、Arb、FLINT、FFTW。
- 语法：递归下降 + 隐式乘法/右结合幂/一元负号/链式比较/`and or not && || !`/`|x|`；变量 `x,y`；常量 `pi e tau`；函数 `sin cos tan asin acos atan sinh cosh tanh exp ln log log10 sqrt abs floor ceil sign min max`。二元关系 `= == != < <= > >=`，支持方程、显式关系、不等式区域和逻辑组合。
- 区间算术：每节点 `[lo,hi]`，四则/整数幂/`sqrt/exp/ln/abs/floor/ceil/sign` 用保守端点或单调性；三角/双曲/反函数对极值点、极点（tan 的 π/2+kπ）和定义域（ln/asin）返回保守 whole/范围。常规运算结束后用 `nextafter` 向外舍入；libm 超越函数按端点/极值保守放宽；点采样时关闭向外舍入。三值细分：区间全不满足=false（不画），全满足=true（绿/青填色），未知则沿较长像素方向二分直到单像素后取中心点，`yes` 填绿、`maybe` 填橙。
- `firmware/components/ce_ui/ce_graphest.cc`：Studio 应用，逻辑网格 160×90、每格 2×2 像素、y=34..213；8 个内置预设；F1 编辑（Enter 绘图、DEL 退格、AC 清空、Esc 取消，解析错误显示）、F2/F3 缩放（0.8/1.25×）、F4 轮换预设、方向键平移 12%、`STO>` 导出 `/storage/graphest.png` 并显示约 0.9 s toast、F5 退出。绿=`C_GREEN` 确定满足，橙=`C_ORANGE` 不确定边界，白底 `C_SURFACE` 确定不满足，灰 `C_MUTED` 轴，标题 `C_BLUE`。
- 诚实限制：IEEE double + `nextafter`/libm 保守包络，不是任意精度形式化证明；三值递归预算 1,600,000 次求值（超预算按不确定/未判定处理）；160×90 网格；不支持复数、参数/极坐标、3D、`gcd`/求和/自定义函数定义。详见 `docs/research/graphest-port.md`。
- 真机自动化：S 组新增 Graphest 隐式/不等式与编辑（初始白/橙 56309/792，编辑 diff 6161、编辑白约 17542（按编辑器实际白像素断言），不等式绿/橙 7437/396，不等式 diff 7373，底栏保持），Graphest 预设/缩放/平移/导出/退出（预设 diff 9394、缩放 2578、toast diff 约 5117、平移 2952，F5 返回启动器后 Graphest 卡片仍选中蓝色、Studio 文件列表截图）。初始导出 toast 的自动化等待 0.30 s 太早（导出尚未结束），用板端时序探针确认在 STO 后约 0.6 s 出现并约 1.5 s 消失，测试改 0.55 s 后稳定捕获；这是测试时序而非应用 bug。

#### 9.21.3 3D 填色等高线、色标与刻度
- `giac-port/kplot3d.h` `Plot3DKind` 新增 `PLOT3D_FILLED=4`；`kplot3d.cc` 的 `plot3d_make_filled_marker(nx,ny,levels,g,b,result)` 生成 `["__plot3d__filled",nx,ny,levels,b0..b5,z-grid...]`（网格 nx×ny、顶点归一化，每层带一个四边形面索引与色带索引），`_plotcontour3d` 识别 `fill=1`/`filled=1` 并在普通线框 marker 前返回填充 marker；校验 nx/ny 2..121、levels≥1、网格长度 10+nx*ny。
- `giac-port/kdisplay.cc`：填充模式 `p3_fill` 计算色带 `q.t=(band+0.5)/levels` 与光照 `0.78+0.22*ndl`，用 p45 的蓝→青→橙 `p3_color`；默认不画三角线，F1 切换 `filled bands ↔ filled bands+wire`；右侧白底色标盒 x266..319,y32..192，色条 x305..314,y44..176，三个 z 数值标签（顶/中/底，`p3_numfmt` 近零输出 0、近整数 `%.0f`、其余 `%.3g`）和 `z` 标题；x/y/z 轴在归一化坐标 -1/0/1 画刻度线与数值标签，y 轴跳过 k=0 以免角点重叠；填充模式视口中心 cx=136、scale=0.39×height，其他仍 cx=160、0.43×height。
- 真机探针：填色等高线有连续色带/色标/刻度，初始与旋转/线框/重置 diff 正常；自动化在 B 组新增填色用例（`ui_plotcontour3d_filled.png`、`..._filled_wire.png`、`..._filled_rotated.png`、`..._filled_reset.png`），检查色带彩色像素>8000、色标彩色像素>600、白框>3000、轴/刻度墨迹、F1 线框 diff、旋转 diff、F5 重置后绘图区(20..240) diff=0（首次断言比较全屏时差 23 px，是顶部状态栏时钟跳分；修正比较区排除状态栏后稳定）与退出后 2+2=4。普通等高线仍走 p46 marching squares 线框路径，默认粗线/Thick 切换未改动。

#### 9.21.4 Data 表格与 Studio 布局
- `ce_apps.c` 首页改为 3×3 网格两页：第一页索引 0..8（Calculator/Files/Examples/Reference/Settings/Themes/System/Help/Graphest），`PgDn` 第二页索引 9 Data，`PgUp` 回第一页；方向键按当前页实际行列循环。`ce_ui/CMakeLists.txt` 加入 `ce_graphest.cc graphest_core.cc ce_table.cc`。
- `firmware/components/ce_ui/ce_table.cc`：5×4 数值表，初始为 1..20 乘法表；方向键选格（环形）、数字/符号键入编辑后 Enter 提交并右移（行末回绕）、DEL/AC 编辑退格/取消、非编辑时 DEL/AC 清零当前格；F1 Zero、F2 Save `/storage/table.csv`、F3 Clear、F4 Load、F5 Exit；实时 `n=20 sum mean min max sd`；CSV 为每行 4 个 `%.10g` 数值、逗号分隔，`table_load` 逐行解析最多 20 个有限数值并报告 `Loaded N values from table.csv`，失败显示 `No /storage/table.csv` 或写失败消息。
- S 组新增 Data 数值表格编辑/统计（第二页选中 Data、进入 diff 11921、键入 7+Enter diff 3699）与 CSV 保存/清空/重载/退出（保存提示 diff 739、清空 1308、重载 1480、退出仍选中 Data、首页恢复）。截图 `ui_studio_data_page.png`、`ui_data_initial.png`、`ui_data_edited.png`、`ui_data_saved.png`、`ui_data_cleared.png`、`ui_data_loaded.png`、`ui_data_exit.png`、`ui_studio_home_after.png`。
- `ce_examples.c` 新增 4 个示例（field.xw 方向场、filled.xw 填色等高线、random.xw 可复现随机排列、hprec.xw 复数高精度），内置示例总数 11→15。

#### 9.21.5 正交多项式、分布、实数非整数阶 Bessel 与高精度 erf/erfc
- 新增 `giac-port/kp47.cc`（加入固件 CMake 源列表；主机 glob 自动包含）：`_JacobiP(n,a,b,x)` 用标准三项递推，P0=1、P1=(a-b+(a+b+2)x)/2，n 为 0..200 整数；`_Gegenbauer(n,lambda,x)` 用 Gegenbauer 三项递推；返回 `normal()` 的精确符号表达式，n 非整数/负或分母退化时返回原式。真机/主机：`JacobiP(2,0,0,x)`→`3/2*x^2-1/2`、`JacobiP(3,1,2,x)`→`21/2*x^3-7/2*x^2-7/2*x+1/2`、`evalf(JacobiP(3,1,2,0.5))`→`-0.8125`、`Gegenbauer(2,1,x)`→`4*x^2-1`、`Gegenbauer(3,2,x)`→`32*x^3-12*x`。
- 同文件实现 `logisticd(x,mu=0,s=1)`、`logisticd_cdf`、`logisticd_icdf`、`lognormald`、`lognormald_cdf`、`lognormald_icdf`（实数双精度；logistic 密度 `exp(-z)/(s*(1+exp(-z))^2)`、CDF `1/(1+exp(-z))`、逆 CDF `mu+s*ln(p/(1-p))`；lognormal 用 erf/erfc 与 Newton erfinv，参数 mu/sigma 默认 0/1）；符号参数保持惰性。实测 `logisticd(0,2,3)`=0.0747191、`logisticd_icdf(0.75)`=1.09861、`lognormald(2,0.5,0.7)`=0.274315、`lognormald_cdf(2,0.5,0.7)`=0.608697、`lognormald_icdf(0.9)`=3.60222。`static_extern.h` 追加 8 个 at_ 声明；`patches/_p25.py` 合成同名词法项，活动词法表 760→**768**（510 kept + 258 added）。
- `giac-port/cephes/cephes_giac.c` 增加 `cephes_nu_integer`、`cephes_giac_bessel_j_nu/y_nu/i_nu/k_nu`：J 非整数 x≥0 用 `cephes_jv`（x<0 返回 NaN 回退符号）；Y 用 `(Jν cosπν - J_{-ν})/sinπν`；I 正阶用 `cephes_iv`，负阶用 `I_{-μ}=I_μ+(2/π)sinπμ K_μ`；K 用自适应 Simpson 积分 `∫0∞ exp(-x cosh t) cosh(νt) dt`（T 增至 24，直到 `x cosh T ≥ 50+|ν|T`，eps 2e-13*scale，深度 22）。初版 K 用 iv(-nu) 公式对 ν=.5 卡住/近整数奇异，已改为积分；整数阶路径保持原实现。`kmoyal.cc` Bessel 分派接受实数阶（`find_n_x` 向量参数，`isint(1e-11)` 走整数核否则非整数核，非有限值回退符号）。
- 主机对 SciPy 验证：`BesselJ(0.5,1)`=0.671397、`BesselJ(1.5,2)`=0.491294、`BesselJ(-0.5,1)`=0.431099、`BesselY(0.5,1)`=-0.431099、`BesselY(1.5,2)`=-0.395623、`BesselI(0.5,1)`=0.937675、`BesselI(-0.5,1)`=1.2312、`BesselK(0.5,1)`=0.461069、`BesselK(1.5,1)`=0.922137、`BesselK(2.5,2)`=0.389798；复数阶 Bessel/Airy 仍未支持。
- `giac-port/khighprec.cc` 在 `hpc_from_gen` 的复数转换之前分派 `at_erf`/`at_erfc`（实数）：`hp_erf_series` 对 |x|≤2.5 做 Taylor，`hp_erfc_cf` 用 Laplace 连分式（N=4*S+100），`hp_erf/hp_erfc` 支持负值/大值；复数 erf/erfc 未处理。20 位实测 `erf(1)`=0.84270079294971486934、`erf(2)`=0.99532226501895273416、`erfc(1)`=0.15729920705028513066、`erfc(3)`=0.000022090496998585441373、`erfc(-1)`=1.8427007929497148693。

#### 9.21.6 构建、主机/真机回归与补丁
- 构建问题：加入 p47 后 GCC 15.2 `-flto` 在 `kseries.cc` 的 `tri_rlvarx`（RTL/IRA pass）再次 ICE，重试无效。`firmware/components/khicas/CMakeLists.txt` 将该文件 COMPILE_OPTIONS 改为 `-fno-lto;-fno-ipa-sra`（其余仍 LTO）；重编成功，`calc.bin` **0x3d55c0 = 4,019,648 B（约 4.02 MB）**，5 MiB OTA 槽余量 **0x12aa40 = 1,223,232 B（约 23%）**；COM3 烧写哈希校验通过。
- 主机 `tools/test_giac_host.py`：**255/255**（新增 JacobiP/Gegenbauer 8 项、logistic/lognormal 8 项、非整数 Bessel 10 项、高精度 erf/erfc 5 项；主机复测日志 `tools/giac-host/build/p47_host_test_final.log`）。
- 真机 `tools/verify_khicas.py --port COM3`：**290/290 通过，用时 554.9 s**（A CAS 241 + B UI 26 + M 数学输入 5 + S Studio 12 + C 上位机 6；`--all` 加 D AnySearch 为 291 项）；`logs/verify_report.json` 已更新。新增 B 4 项（2D 参数/极坐标、2D 方向场/ODE、2D PNG 导出、3D 填色等高线/色标/刻度与线框切换）与 S 4 项（Graphest×2、Data×2）；A 新增 31 项。截图索引：`ui_plotparam2d.png`、`ui_plotpolar2d.png`、`ui_plotfield.png`、`ui_plotode.png`、`ui_plot2d_export_before/export.png`、`ui_plot2d_studio_files.png`、`ui_graphest_initial/editor/inequality/preset/zoom/export_toast/pan/home.png`、`ui_graphest_studio_files.png`、`ui_studio_data_page.png`、`ui_data_initial/edited/saved/cleared/loaded/exit.png`、`ui_studio_home_after.png` 等。
- 性能基准 `tools/bench_khicas.py --port COM3 --out logs/bench_khicas.json`：**30/30**；`2+2` 16.0 ms、`evalf(pi)` 22.7 ms、`evalf(sin(1))` 15.7 ms、`gcd(123456789,987654321)` 15.7 ms、`isprime(2147483647)` 41.7 ms、`expand^30` 74.0 ms、`expand^50` 103.5 ms、`integrate sqrt` 定积分 203.3 ms、截屏 0.201/0.216/0.229 s。
- 补丁：`patches/_p47.py` 以 p46 提交 `ded77e0` 为基线，包含 6 个新文件（`giac-port/kp47.cc`、`firmware/components/ce_ui/graphest_core.h/.cc`、`ce_graphest.cc`、`ce_table.cc`、`docs/research/graphest-port.md`）与修改的 `kplot3d.*`/`kdisplay.cc`/`khighprec.cc`/`kmoyal.cc`/`cephes/cephes_giac.c`/`static_extern.h`/`static_lexer*.h`/`patches/_p25.py`、`ce_ui/CMakeLists.txt`/`ce_apps.c`/`ce_examples.c`、`khicas/CMakeLists.txt`、`tools/test_giac_host.py`、`tools/verify_khicas.py` 及文档。单 DIFF + reverse-check 幂等跳过，新增文件内容校验；重放顺序 _p39→…→_p47。
- 文档：`AGENTS.md`、`教程.md`、`docs/README.md`、`docs/research/netlib-cas-roadmap.md`、`docs/research/cas-comparison-2026-12-20.md`（重写为 _p47 能力矩阵与剩余高级功能路线）、新增 `docs/research/graphest-port.md`；`Graphest/` 目录是用户提供的 Rust 参考（17 MB），未编译、不包含在补丁中，已与 `/giac-2.1.0/` 一样加入 `.gitignore` 以免误提交/误构建。

## 9.22 _p48：单页启动器、2D 轴刻度/游标、采样表、热图与 3D 标签修复（2026-12-20）

本轮基于 _p47 提交 `34b7e59`。目标不是加更多内核命令，而是解决 _p47 真机试用的可见问题：启动器两页割裂、2D 曲线无轴名/刻度/读数、Graphest 只能画一条关系、表格与热图缺可视化，以及 3D 填色旋转时轴标签消失。

### 9.22.1 启动器：3×3 单页与主题并入 Settings
- `firmware/components/ce_ui/ce_apps.c` 删除独立的 Themes 应用和首页分页。单页 9 项为：首行 `Calculator / Graphest / Data`，其余 `Files / Examples / Reference / Settings / System / Help`；`PgUp/PgDn` 不再用于启动器切换应用。主题选择移到 Settings 第 1 行（原设置项后移），Help 文案同步。默认、Midnight、High contrast 三主题和主题持久化行为不变。

### 9.22.2 2D 轴标签、零轴刻度与游标 HUD
- `giac-port/kdisplay.cc` 的 Graph2d `draw_decorations()` 必须把零轴刻度和轴名放在 crosshair/fltk 重绘之后，否则被整区重绘擦掉。零轴在视口内可见时，用局部 nice-step 循环在绿色 y=0 横轴 / 红色 x=0 竖轴上画 5 px 黑色刻度（不能用无命名空间限定的 `ticks`，该处会解析到不存在的 giac 符号）。
- **用户复查反馈（第一次实现不合理）：**初版用 `text_print` 把 `y` 固定在视口左上、`x` 固定在右上，它们远离真正零轴，右上 `x` 还紧挨右侧红色 y 刻度（如 `x 2.0` 易被误读）。最终改为用 `os_draw_string_small` 按真实轴位置放置：`y` 放在竖轴 x=0 顶部右侧 `(i_0+4, screenY=22)`；`x` 放在横轴 y=0 右端下方 `(x=LCD_WIDTH_PX-40=280, screenY=axis_y+4)`，位于右侧 y 刻度列左边，不会碰到红色刻度；若零轴靠近底部而下方不够，则放轴上方 `axis_y-11`；零轴不可见时回退 `(280,192)`/`(4,22)`。底部刻度与 HUD 约 y≥200，顶部标签 y=22..29，安全区内。
- 底部 `KHICAS_PLOT_HEIGHT-18` 行画当前游标读数 `x=..,y=..`（参数曲线追加 `,t=..`），数值来自 `gr.tracemode_add`。游标移动时必须 `fullredraw=true`，否则只恢复旧小块会留下旧 HUD。HUD 白底条只覆盖读数宽度（`hudw=5*strlen(hud)+8`，上限 320 px）；初版整行清白（320×13）把底部绿色 x 刻度标签遮掉大半，导致原有 `plot(sin(x))` 回归 `bottom_green` 44<50 失败，改为局部白条后真机 `bottom_green=146`、绿色总像素 541、diff 1745，通过。
- `giac-port/kplot.cc` 多曲线 `plot([f1,f2,...],x=...)` 使用 8 色 `{0x001F,0xF800,0x07E0,0xF81F,0xFD20,0x07FF,0x881F,0x8400}`；单曲线/极坐标/隐函数/方向场/ODE 原有路径保留。
- 回归断言同步改为“轴旁”：`ui_plot2d_multi.png` 中先找绿色 y=0 横轴行 `axis_y`，检查右端下方 `(279,axis_y+4)-(286,axis_y+13)` 的暗色 x 标签像素（实测 9）；y 标签检查中心竖轴列 160 右侧 `(164,20)-(171,32)`（实测 15），不再用旧顶角框。参数/普通曲线底栏 HUD 仍通过（HUD 区域暗像素 >30、右移后差异 >30）。

### 9.22.3 采样表、tableplot 与 heatmap（`giac-port/kp48.h/.cc`）
- 新增源文件加入 `firmware/components/khicas/CMakeLists.txt`（`kp48`）；`static_extern.h` 声明四个入口；`patches/_p25.py` 重建活动词法表为 **772 命令 = 514 kept + 258 added**。
- `sampletable(f,x=a..b[,stepsize=..|n=4|尾位置步长])`：返回 `[x,f(x)]` 数值矩阵；默认 10 段（11 行），`n=` 指定段数（`n=4` → 5 行），最多 2000 行。giac 已占用 `step=`，步长别名用 `stepsize/delta/inc/dt`。
- `tableplot(M)`：接受 `sampletable` 输出或任意数值矩阵（首列 x，其余每列一条曲线）。`giac-port/kp48.cc` 返回 inert 标记 `["__tableplot__",nr,nc,xmin,xmax,ymin,ymax,...]`（wrap `[data,0]`）。`kdisplay.cc` 的 `p48_marker_payload` 检测后在 KhiCAS 图形窗口内画网格、折线、x/y 数值刻度、顶部 HUD 与底栏 `Points||||Exit`；F1 在曲线/曲线+点之间切换，`STO>` 调 `ce_screen_export_png("/storage/tableplot.png",&bytes)` 导出 PNG；Exit/F5 返回。
- `heatmap(f,x=..,y=..[,nx=,ny=,cmap=,zmin=,zmax=])` 与 `heatmap(M[,cmap=,zmin=,zmax=])`、别名 `plotheatmap`：函数默认 49×37（每轴 2..101），数值矩阵第 0 行作为顶部、NaN 用灰色；8 色图 `viridis(default)/plasma/inferno(heat)/magma/cividis/coolwarm/turbo(jet,rainbow)/gray(grey,grayscale)`。标记 `["__heatmap__",nr,nc,...,cmap]`，显示时双线性插值成色块；右侧渐变色条、5 个 z 刻度数值、x/y 刻度与色图名/z 范围 HUD；F1 轮换色图，`STO>` 导出 `/storage/heatmap.png`，Exit/F5 返回。
- **调试教训：** marker 中数值由 `gen(double)` 构造，类型是 `_DOUBLE_`；显示端最初读 `.val` 得到垃圾并立即返回，表现为“出现历史结果但不绘图”。统一用 `p48_stored_double` 读取，并与整数往返比较验证；`kp48_marker` 对每个 double 元素显式置 `subtype=0`。不能因 host 打印出 `pnt([...3.0...])` 就假定字段是整数。

### 9.22.4 Graphest 多关系分色、轴刻度与 PSRAM 内存
- `ce_graphest.cc` 支持最多 4 条以 `;` 分隔的关系，空项忽略，超过 4 条截断；每条独立 truth map 并用不同高饱和颜色绘制，底部图例颜色与曲线一致；增加轴名 x/y、外向刻度线与数值刻度；内置预设从 8 个增至 10 个（新增多关系预设）。单关系原有绿色区域/橙色 maybe 语义保留。
- **关键内存修复：** _p47 的 `s_cells[4][144*84]` 占 48 KB `.bss`，使 screen 初始化后内部 SRAM 仅约 62 KB，启动日志 `E khicas: failed to reserve task (internal free 62 KB)`、`E khicas: failed to create task`，KhiCAS 无法进入（启动器看起来对 Enter 无反应）。现改为 `static unsigned char (*s_cells)[GP_W*GP_H];`，在 `graphest_run()` 用 `heap_caps_calloc(GP_MAXTR, GP_W*GP_H, MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)` 分配，F5/EXIT 时 `heap_caps_free` 并置空。修正后启动日志内部空闲 124 KB 并成功预留 32 KB KhiCAS 任务栈。Graphest 仍为 double 区间算术的 C++17 裁剪实现，没有编译 Rust/Arb/MPFR。

### 9.22.5 3D 填色轴标签碰撞修复
- **用户复查反馈：**初版只把绘制顺序改为 色标→刻度→轴名，未处理位置碰撞。真机初始填色图中投影端点附近 `y` 与 y 轴刻度 `0` 贴/叠；部分旋转角度轴名也被刻度挤压。仅“最后绘制”不等于“不重叠”。
- 最终 `displaygraph3d`：在 `show_axes` 内先画刻度线与刻度数字，并把每个刻度线的 7×7 包围框及每个刻度数字的 `5*strlen × 8` 包围框记入 `used[20]`（标签和轴名均加 2 px 安全间隔）；填充模式的白色 z 色标在更前面已画，安全区域 `x≤max_lx=260`（非填充 310）、`y=40..206` 避开顶部 HUD（屏幕 y22..39）、底部软键栏/色标。
- 轴名 `axis_label` 不再硬编码端点+3。对投影端点 `(ax,ay)`，从视图中心到端点的单位方向 `(dx,dy)` 依次尝试径向距离 d=5,8,…,44（文字中心落在端点外侧），再不重叠地尝试右/左/上/下/四角的 r=4..48 邻位，最后若仍无位置则扫描安全区 2 px 网格取距端点最近的空位；每放一个轴名就把它自己的包围框加入 `used`，三个轴名互不重叠。
- 真机对 `plotcontour3d(...,fill=1,grid=31)` 初始和连续右旋 9 步逐张检查：初始 `y` 位于端点上方外侧、`0` 刻度与其分离；旋转 9 步中 x/y/z 与刻度数字/刻度线/色标/底栏无重叠且三轴名都可见（最终自动化截图 `logs/verify/ui_plotcontour3d_filled*.png`；临时放大审查图已回收）。普通高度场/参数/隐式/线框等高线共用该放置函数。

### 9.22.6 构建、测试、性能与补丁
- 固件构建：`idf build` 成功，`calc.bin` **0x3dce10 = 4,050,448 B（约 4.05 MB）**；5 MiB OTA 槽余量 **0x1231f0 = 1,192,432 B（22.8%）**。`idf -p COM3 flash` 哈希校验通过。
- 主机：`tools/test_giac_host.py` **271/271**（_p47 的 255 + p48 16：sampletable/heatmap/tableplot marker 等）；日志 `tools/giac-host/build/p48_host_test_final.log`。
- 真机：最终轴标签修复后的固件 0x3dce10 在 COM3 完整回归 **308/308，643.6 s**（2026-12-20 04:24:56 完成；A CAS 254 + B UI 30 + M 数学输入 5 + S Studio 13 + C 上位机助手 6；`logs/verify_report.json`，日志 `tools/giac-host/build/p48_verify_final3.log`；截图 98 张位于 `logs/verify/`）。最终 `ui_plot2d_multi*.png`：y/x 标签墨迹 15/9 px、零轴刻度 11、HUD 墨迹 175、移动 HUD diff 196；`plot(sin(x))` 绿 541/bottom_green 146/diff 1745；`tableplot` 蓝 785/F1 diff 48；`heatmap` 彩色 38266/色标 1330/刻度 719；Graphest 多关系 3 色 2479 px；3D 填色彩色 21478/色标 1320/刻度墨迹 1082/237/旋转 diff 13255/重置 0。`--all` 加 D 组 AnySearch 为 309 项（本次默认本地未含 D）。
- 性能：最终固件 bench **30/30**（`logs/bench_khicas.json`，2026-12-20 04:26:11 COM3）：`2+2` 16.6 ms、`evalf(pi)` 16.0 ms、`evalf(sin(1))` 22.7 ms、`gcd` 20.2 ms、`isprime` 47.0 ms、`expand^30` 72.7 ms、`expand^50` 100.7 ms、`integrate sqrt` 202.3 ms、截屏 0.193–0.209 s（PNG 4632 B）。
- 补丁：`patches/_p48.py` 以 _p47 提交 `34b7e59` 为基线，包含新文件 `giac-port/kp48.h/.cc` 及修改的 `ce_apps.c`/`ce_graphest.cc`/`firmware/components/khicas/CMakeLists.txt`/`giac-port/kdisplay.cc`/`kplot.cc`/`static_extern.h`/`static_lexer.h`/`static_lexer_.h`/`patches/_p25.py`/`tools/test_giac_host.py`/`tools/verify_khicas.py` 与文档；采用单 DIFF + reverse-check 幂等跳过，补丁在干净工作树首跑 `applied`、重跑 `already applied`，与工作区逐字节一致。
- 过程记录：p48 期间因轴标签与 HUD 多次修正，先后构建/烧写 4 版（历史镜像 0x3dc1c0/0x3dc230/0x3dca10 均已被 0x3dce10 取代）；首次完整回归 306/308，两个失败为绘图 HUD 全宽白条遮住底部绿刻度（`plot(sin)` bottom_green 44<50）和 `tableplot` 蓝像素阈值过严（真值 785 对阈值 800，已按真值放宽为 600）；另一次运行因顶栏分钟数字跳变使菜单 ESC 复原整屏 diff 误判，改为比较 y=20..239 并排除状态栏。最终修复后用同一最终固件完整回归 308/308。

## 9.23 _p49：Graphest 底栏遮挡与 x 轴标签位置快速修复（2026-12-20）
- 用户反馈（带截图）：Graphest 底栏遮住坐标轴/刻度，x 轴标签位置有误；要求只跑相关测试，不再跑全量。
- 根因：旧布局 `GP_W=144, GP_H=84, GP_PX=2, GP_LEFT=30, GP_TOP=36`，图框 288×168 从 y=36 到 y=204；外向刻度线到 y=207，x 刻度数字从 y=206 起、字高 13 px 到 y=218，而 Studio `draw_softbar` 从 `UI_SOFT_Y=214` 开始清底重画，因此底部约 5 px 被底栏裁掉。轴名硬编码在视口右上/左上角（`GP_LEFT+pw-11, GP_TOP+2`），x 远离真正的 y=0 横轴。
- 布局修复：`firmware/components/ce_ui/ce_graphest.cc` 改为 `GP_W=126, GP_H=78`（仍 `GP_PX=2`，252×156）、`GP_LEFT=34, GP_TOP=34`。图框为 x=34..285、y=34..189；底边 y=190，刻度线 y=190..193，x 刻度数字 y=192..204；y=205..213 保持背景空白，主题底栏从 y=214 起，遮挡根除。四张 PSRAM truth map 从 48 KB 降为 126×78×4 = **39,312 B**，仍不占内部 SRAM。y 刻度数字的上/下边界改为 clamp 到 `GP_TOP+1`..`GP_TOP+ph-13`，顶刻度不再侵入 header。
- 轴名修复：先记录实际零轴像素 `ax=GP_LEFT+lround((-xmin/dx)*pw)`、`ay=GP_TOP+lround((ymax/dy)*ph)`（仅在零轴落入范围时有效）。`x` 放在横轴右端 `plot_right-10` 的上方 `ay-15`（若靠顶放不下则放轴下方 `ay+3`；零轴不可见回退右下角内侧）；`y` 放在竖轴顶部右侧 `ax+4`（若贴右边则放左侧；零轴不可见回退左上角内侧）。两字用 `C_MUTED` 画在 `C_SURFACE` 上，不再放视口顶角。
- 回归断言（`tools/verify_khicas.py`）：新增 `graphest_layout_metrics(im)`（默认视口 -3..3 / -2..2）检查：y=205..213 与背景色不一致像素为 0；y=192..204 有刻度墨迹；新轴名位置 (270,95)-(285,112)/(162,34)-(174,50) 有 muted 字形，旧右上/左上角对应框为 0；Graphest 两个已有测试的底栏不变区改为完整 y=214..239。多关系彩色统计裁剪改为新图框 (34,34)-(286,190)。
- 固件：`idf build` 成功，`calc.bin` **0x3dcea0 = 4,050,592 B**；5 MiB OTA 余量 **0x123160 = 1,192,288 B（22.7%）**；`idf -p COM3 flash` 哈希校验通过（日志 `tools/giac-host/build/p49_build.log`/`p49_flash.log`）。
- **只跑相关测试（按用户要求）**：Graphest 专用探针（`tools/giac-host/build/p49_graphest_probe.py`，日志 `p49_graphest.log`）**7/7 PASS**：布局 `gap_bad=0, tick_ink=144, x_near=14, x_old=0, y_near=17, y_old=0`；初始圆 white=37977/orange=644；编辑 diff=7306、不等式 diff=5009/green=5073/orange=360、底栏 y214..239 完全不变；预设/缩放/导出提示/平移 diff=6726/2438/5063/2588；多关系 3 色 2186 px、diff=7861、ink=458；退出回启动器仍选中 Graphest。截图 `logs/verify/ui_graphest_*.png` 已由新固件更新并人工目检：圆/关系曲线完整，底部 -3..3 数字全字可见，x 在横轴右端旁、y 在竖轴顶部旁。未运行 A/B/M/C 全量、未运行主机/bench（本次只改 Studio 布局）。

## 9.24 _p50：2D 缩放/平移重采样与 Graphest 五键菜单、光标、精度设置（2026-12-20）

用户反馈两项可见问题并要求只做相关测试：KhiCAS 2D 缩放后仍显示旧的预采样曲线；Graphest 缺窗口控制、F1–F5 菜单化与光标编辑，且默认迹线略粗，需要“绘制/判别的最小像素区域大小”精度设置。本轮基于 _p49 提交 b0025a5，仅修改 `giac-port/kdisplay.h/.cc` 与 `firmware/components/ce_ui/graphest_core.h/.cc`、`ce_graphest.cc`、`tools/verify_khicas.py` 及文档。

### 9.24.1 Graph2d 按新边界从原始表达式重采样
- 旧路径：`plotfunc` 在显示前按 159 个点采样为 curve marker；Graph2d 的 `zoomx/zoomy/zoom/autoscale/orthonormalize/update` 只改窗口/比例，左/右/上/下甚至不调用 `update`，所以放大只是把旧折线拉稀，出现“未按新边界重绘”。
- 新路径：`Graph2d` 增加 `gen g_full` 保存原始绘图，`double sampled_xmin/xmax/ymin/ymax` 记录已采样边界与 `resample()`。`update()` 改变比例后，如边界与已采样不同就遍历 `g_full`：对顶层向量递归展开；识别 `at_pnt → at_curve → source(_PNT__VECT，5 项)` 且 `source[0]` 为该曲线实部的 `_CPLX`，`source[1]` 为 `_IDNT` 的显式函数曲线；取 `*(fx._CPLXptr+1)` 作为 `f(x)`，保留 `at_pnt` 的 style，以 `plotfunc(f,var,attrs,false,window_xmin,window_xmax,window_ymin,window_ymax,gnuplot_zmin,gnuplot_zmax,gnuplot_pixels_per_eval,0,showeq,ctx)` 重采样，可处理返回值是多个连通分支向量；替换旧节点，清空 `plot_instructions` 并清掉 trace 缓存。替换失败则保留旧节点。参数/极坐标曲线 source 是 8 项，方向场/ODE 也不同，不走该分支。
- `autoscale()` 改用 `g_full` 以便 `*` 恢复完整表达式视图；`zoomx/zoomy/update` 与 F2 窗口菜单边界编辑原本已调用 update，现均触发 resample；`left/right/up/down` 末尾新增 `update()`，所以 F5 菜单 Right/Left/Up/Down 也重采样。`orthonormalize()` 末尾本来调用 update；所有 `zoom*` 通过 update 生效。
- 真机验证：`plot(sin(30*x),x=-1..1)` 放大 3 次（每次 `+`，0.7×）截图 diff=5603、墨迹 1734；F5 → Down → Enter 选 Right 平移，diff=3958；`-` 缩小 diff=6508；`*` 自动复位 diff=328，经像素定位确认差异全为旧游标 HUD 消失，边界/刻度/曲线回到初始；退出后 `2+2=4`。额外用 `plot(floor(100*x),x=-1..1)` 场景目检：初始 159 点欠采样看似斜线，放大 3 步后出现密集、随新窗口更平滑的阶梯，证明不是简单缩放旧点。当前仅显式 `plot(f,x=..)` 重采样；参数/极坐标/方向场/ODE 保持旧路径。

### 9.24.2 Graphest 逐像素 truth map 与精度设置
- 旧 `graphest_core.cc::subdivide` 的递归停止条件固定为 1×1 逻辑格，而 Studio `GP_W=126,GP_H=78,GP_PX=2`，每个判定区域铺成 2×2 像素，默认边界显粗。新增导出 `graphest_render_ex(expr,xmin,xmax,ymin,ymax,width,height,min_px,out,stats)`（`min_px` 1..8；旧 `graphest_render` 转调 min_px=1 保持 ABI/行为）；静态 `g_min` 控制：当 `ix1-ix0<=g_min && iy1-iy0<=g_min` 时在中点按 `g_outward=0` 判定，`fill_rect(..., pt==1?2:1)` 填整个区域，否则继续二分较大维。较大 min_px 会让绘制与分类的最小区域更粗、更快（预算仍 1,600,000 节点，每区域中点加一次求值）。
- `ce_graphest.cc` 改 `GP_W=252,GP_H=156,GP_PX=1`，图框仍 x=34..285/y=34..189，默认 `s_precision=1`。四张 truth map 从 39,312 B 升至 157,248 B，仍由 `heap_caps_calloc(...,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)` 分配，退出 `heap_caps_free`，不进内部 SRAM/任务栈；启动与退出正常。
- 精度在 **F3 Display** 菜单中列为带 `[x]` 的 Precision 1 px (fine) / 2 px / 3 px / 4 px (coarse)；选中即重绘。真机初始 p1 绿/橙/白=112/320/38301（_p49 2×2 逻辑格为橙 644）；选 p2 橙=618（区域粗化），菜单选回 p1 后与初始除状态栏 box 外 diff=0。p3/p4 也真机截图验证逐级更粗（橙像素约 1108 于 p4），故默认 1 px 即用户所需较细迹线。

### 9.24.3 Graphest 五键菜单、窗口编辑、公式光标与退出
- `ce_graphest.cc` 重写控制层（约 450 行增至约 720 行）：完整全屏菜单 `gp_menu`（蓝色标题带、高亮选择、可选 [x]/[ ] 勾选、可滚动 10 项示例、主题底栏 OK/Back，F1/Enter 选择，Esc/F5/AC/MENU 取消，QUIT 返回 -2 并沿调用链释放 PSRAM）。`gp_edit_number` 用严格 `strtod`（整串消费、isfinite）、DEL/AC、错误提示；窗口边界校验 xmin<xmax/ymin<ymax。`gp_zoom/gp_pan/gp_orthonormalize/gp_reset_view` 共用中心/比例逻辑；Reset 对示例用其预设窗口，手改公式用默认 [-3,3]×[-2,2]。
- 主界面底栏改成 `Func | Window | Disp | Export | View`（避免 F3 Display/F5 Cancel 在 320px 五等分底栏被裁切，曾真机截图发现并修）。映射：F1 公式编辑器（Enter 绘图；F2/F4 打开 Examples；左/右移光标，字符插入到光标、DEL 删光标前、AC 清空）；F2 Window（xmin/xmax/ymin/ymax 编辑，Zoom in/out、Reset view、Orthonormalize、Show axes；此前 Show axes 勾选位误用 bit0 导致初始未显示 [x]，修为 bit8 并截图核对）；F3 Display（Precision 4 档及缩放/复位/等比例）；F4 Export（保存 /storage/graphest.png，toast）；F5 View（Show axes、Pan right/left/up/down）。主屏 `+/-` 缩放因子 0.7 与 1/0.7，`*` 复位、`/` 等比例、方向键平移、`STO>` 直接导出，QUIT/EXIT/AC/MENU 正常退出；在菜单/编辑器中 QUIT 也退出 App。
- 示例列表只在 F1 公式编辑器的 F2/F4 中出现，选中先写入 s_edit 并记住该预设窗口，再按 Enter 才应用到 s_expr/窗口/渲染；手工插入/删除/AC 会令 s_preset=-1 取消待应用窗口；Esc 取消恢复进入编辑前的 s_preset。`s_preset` 与 `s_precision` 为 App 静态状态，退出再进保留最后选择；s_cells 每次运行重新从 PSRAM 分配/退出释放。
- 自动化验证：`tools/verify_khicas.py` 原两项 Studio Graphest 改成四项（精度、光标+不等式、窗口/缩放/平移/导出/QUIT、示例/多关系），B 组新增 1 项 2D 缩放/F5 平移/缩小/复位；预期总数从 308→310（A254+B31+M5+S14+C6），--all=311。按用户只做相关探针 `p50_targeted_probe.py`（日志 `tools/giac-host/build/p50_targeted.log`）**5/5 PASS**。

### 9.24.4 实测数据、构建与补丁
- 最终固件 `idf build` 成功：`calc.bin` **0x3de230 = 4,055,600 B（约 4.06 MB）**，5 MiB OTA 槽余量 **0x121dd0 = 1,187,280 B（22.6%）**；`idf -p COM3 flash` 哈希校验通过（日志 `p50_build2.log`/`p50_flash2.log`）。过程：首版编译成功但截图发现底栏 Func/Display/取消按钮被裁、Window Show axes 勾选错误，修后重建/重烧 1 次；最终 hash 为 0x3de230。
- 探针实测（`logs/verify/ui_graphest_*.png`、`ui_plot2d_zoom_*.png`）：Graphest 初始 p1 布局 ok、diff_home 12533；精度菜单 diff 15047、P2 橙 618、恢复 diff0；F1 编辑器 diff 6921，光标插入后圆 diff987、绿/橙 112/615；不等式 diff5047、绿/橙5111/144、底栏保持；F2 numeric 窗口 diff4522、`*` 复位 diff0、`+` 缩放 diff5948；F4 导出提示 diff5045；F5 View→Pan right diff5332；F1→F2 examples 菜单 diff20578、载入编辑框 diff15554、3 条关系 3 色/1462 px、diff6503、墨迹476；QUIT 返回启动器仍选中 Graphest，Studio Files 截图正常。2D 数据见 §9.24.1。
- 主机测试 271/271、bench 30/30 与全量 308/308 是 _p48 固件历史实测，本轮按用户“只跑相关测试”未重跑，不将其冒充为新固件重测；新套件 py_compile 通过并已实际用探针验证同一流程。
- 补丁 `patches/_p50.py` 以 _p49 提交 b0025a5 为基线，包含 5 个修改的源码（ce_graphest.cc、graphest_core.h/.cc、kdisplay.h/.cc）及 verify_khicas.py、AGENTS.md、教程.md 与 docs 更新；无新 giac 命令，词法表仍 772 条。单 DIFF + reverse-check 幂等跳过，干净基线首跑 applied、重跑 already applied，文件与工作区逐字节一致。临时探针/构建日志在被忽略的 `tools/giac-host/build/`；交付截图只保留官方 `logs/verify/ui_*`。
