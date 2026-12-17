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

