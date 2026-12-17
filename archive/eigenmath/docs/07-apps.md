# 07 - 主页、绘图、文件与脚本

第四版界面在 CAS 之外加了三个屏幕：**主页**、**绘图**、**文件**（脚本运行挂在文件上）。
这一层刻意写成可移植代码：`sim/ui_apps.c` 与 `sim/ui_plot.c` 直接编进固件，
平台差异只在几个钩子上，所以仿真里看到的就是屏上的样子。

## 1. 屏幕与切换

| 屏幕 | 内容 | 进入方式 |
|---|---|---|
| CAS | 历史 + 输入行（前几版已有的计算器） | 主页选 CAS |
| HOME | 四个入口：CAS / PLOT / FILES / SCRIPT | CAS 下按 MENU；再按 MENU 回 CAS |
| PLOT | 函数、极坐标、参数曲线 | 主页选 PLOT |
| FILES | flash 文件列表 / 查看器 | 主页选 FILES 或 SCRIPT |

- 按键：仿真虚拟键盘第 4 行第 5 格 **MENU**（原来的 atan 挪到第 4 格），PC 键盘 **F7**，板上串口 **Ctrl-O**
  （屏幕模式和 REPL 模式都认；串口助手里还给了"应用"一排按钮，走 `:app` 直接跳屏）。
- 子屏里再按 MENU 回 HOME，HOME 里再按回 CAS；子屏里 ESC 也回 HOME。
- 模式枚举在 `sim/ui_apps.h` 的 `APP_CAS / APP_HOME / APP_PLOT / APP_FILES`，由 `calc_ui.c` 的 `s_app` 分派：
  `ui_draw()` 先按模式交给各屏绘制，`ui_key()` 先按模式交给各屏处理，CAS 的逻辑完全没变。

## 2. 主页

四行卡片（每行 66 px）：图标块 + 名称 + 一句说明。UP/DN 选择，ENTER 进入。底部显示剩余空间
（PC 是磁盘，板上是 FATFS 分区，实测 11.7 M free）。

| 行 | 进入 | 说明 |
|---|---|---|
| CAS | 计算屏幕 | 代数、微积分、矩阵 |
| PLOT | 绘图 | 函数 / 极坐标 / 参数 |
| FILES | 文件列表 | 浏览、查看、删除 |
| SCRIPT | 文件列表（脚本模式） | 选中 .txt 回车即跑 |

说明文字用小号字（6 px/格），图标占 58 px，因此副标题必须 ≤ 29 字符，否则会被屏幕右缘切掉。

## 3. 绘图

三种模式（F1/F2/F3 切换）：

| 模式 | 表达式 | 采样变量 | 窗口 |
|---|---|---|---|
| FUNC | y = f(x) | x ∈ [-10, 10] | y 轴自动适配样本范围（8% 留白） |
| POLAR | r = f(t) | t ∈ [0, 2π] | 等比包围盒（圆不会被拉扁） |
| PARAM | X = x(t), Y = y(t) | t ∈ [0, 2π] | 等比包围盒；UP/DN 切换编辑 X 或 Y |

- **采样真的走引擎**：每个点提交 `float(eval(表达式, 变量, 值))`，和用户手算同一条路，
  所以 DEG/RAD、常数、函数都按引擎定义（DEG 下画 sin(x) 就是 sin(角度)）。
- 一次 150 个点，状态栏右边显示百分比；全部算完自动定窗口、画轴和曲线。
- 画法：左边 24 px 留 y 刻度，4×4 网格，过原点画粗轴，曲线 2 px Bresenham；
  相邻点 |Δy| > 200 px 视为断点（渐近线/奇点）不连线。
- 按键：ENTER 重画、F1/F2/F3 换模式、ESC 回 HOME、退格删字符。
- 已知限制：没有缩放/平移，采样点数固定 150，极坐标/参数不支持第二组曲线。

## 4. 文件（flash 管理）

- 板上：`firmware/main/storage.c` 把 12.4 MB 的 `storage` 分区用 FATFS 挂在 `/storage`
  （`esp_vfs_fat_spiflash_mount_rw_wl`，首次挂载失败即格式化，所以第一次上电就建好文件系统）。
- 仿真：同样的 `ui_fs_*` 实现在 `sim/sim_win32.c`，落在 `sim/files/`（没有就创建）。
- 列表：最多 48 个文件，名字 ≤ 39 字符，右侧字节数（B / K / M / G）；F2 重扫；
  删除按两次 DEL（第一次提示 "DEL again erases it"）——**不真删**，改名进 `.trash/`（板上 `/.trash`），
  按 `name.N` 递增，误按不会毁掉脚本。
- 查看器：文本按 38 列（小号字）软换行，UP/DN 滚动，脚本文件（.txt / .prgm）按 ENTER 直接运行。
- REPL 命令（串口助手或 `tools/serial_repl.py` 都能用）：

| 命令 | 作用 |
|---|---|
| `:ls` | 列表 + 剩余空间 |
| `:cat NAME` | 打印文件（最多 2 KB） |
| `:write NAME TEXT` | 新建或覆盖 |
| `:run NAME` | 逐行跑脚本（屏幕回 CAS 看结果） |
| `:rm NAME` | 移进 .trash |
| `:df` | 剩余空间 |
| `:fb` | 当前屏幕以 base64 PPM 打到串口（见 §8） |
| `:app NAME` | 直接跳到某屏：`cas` / `home` / `plot` / `files` / `script`（串口助手的应用按钮用它） |
| `:uptime` | 开机以来的毫秒数（判断有没有意外复位） |

实测（板上）：`:write t1.txt 1/3+1/6` → 7 B；`:ls` 报 `t1.txt 7 B`；`:cat` 内容一致；
`:df` 12012 KB；`:run t1.txt` 后屏幕出现分数结果，`:ls` 两个文件都在。

## 5. 脚本

- 纯文本，一行一条 CAS 语句；空行和 `#` 开头的注释跳过。
- 逐行提交，等于用户自己一行行打；结果照常进历史（`In[n]`），可以往回翻、取回改。
- 一行算错只影响那一行（`Stop: ...` 进历史），脚本继续；ESC 或 Ctrl-C 停止。
- 实现：脚本缓冲 4096 B，`ui_apps_script_start()` 读文件，`script_step()` 在每条结果回到 UI 时提交下一行
  （`ui_engine_result()` 末尾调用），所以引擎队列永远只有一个作业。
- 已知限制：不能递归 `:run`；单行超过 95 字符会被截到输入行长度。

## 6. 平台钩子（移植只需要这些）

| 钩子 | 仿真 | 固件 |
|---|---|---|
| `ui_fs_list/read/write/remove/free` | Win32 目录 | FATFS + VFS |
| `ui_eval_submit(expr)` | 无头直接跑引擎 / 窗口 worker 线程 | `cas_service_submit(expr, 0)` |
| `ui_engine_result(...)` | 结果槽轮询 | UI 任务取结果槽 |
| `ui_apps_eval_done` | 静默求值的回收（当前只有绘图用） | 同左 |
| 画图原语 | `ui_fill/ui_text/ui_clipset` → 帧缓存 | 同左（同一份 `calc_ui.c`） |

静默求值：`ui_eval_submit()` 置 `s_silent`，结果不进历史，直接交给 `ui_apps_eval_done()`；
所以画 150 个点不会污染走纸带。

## 7. 截图与验证

- 仿真：`./sim/build/calc_sim.exe --shot logs/x.ppm --keys "{MENU}{DOWN}{ENTER}sin(x){ENTER}"`
  无头模式会先把队列里的求值跑完再出图（绘图要 150 个点）。
- 真机：见 §8 的 `:fb`。

## 8. 串口截屏（板上验证用）

`:fb` 把 240×320 的 RGB565 帧缓存转成 RGB888 PPM、base64 后按行打到串口
（每行 64 字符 = 16 像素，整帧约 300 KB，115200 下约 30 s）。主机侧：

    py tools/fb_grab.py COM3 logs/dev_home.ppm "\x0f"     # Ctrl-O 进 HOME 再截
    /c/ffmpeg/bin/ffmpeg.exe -i logs/dev_home.ppm logs/dev_home.png

- UI 任务的 `ESP_LOG` 可能插进 base64 流，抓取脚本只保留像 base64 的行，帧长不对自动重试。
- 固件每 16 行 `vTaskDelay(1)` 限速，否则 USB 控制台会丢字节（实测丢约 2%，图像会歪）。
- 这台机器是非交互窗口站（`GetForegroundWindow()` 恒 0），所以真机截图只能走这条路，不能靠摄像头之外的窗口抓取。

## 9. 待办

- 绘图：缩放/平移、多曲线、trace 与极值点。
- 文件：改名、新建空文件、把 CAS 结果存成脚本。
- 脚本：元命令（`#include`、`#pause`）。
- 实体键盘：6×8 矩阵接 `ui_key()`（MENU 已占一个键位）。
