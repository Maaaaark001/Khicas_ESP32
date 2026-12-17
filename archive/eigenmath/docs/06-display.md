# 06 屏幕点亮与串口助手

> 2026-12-13：2.8 寸 240×320 ST7789 模块到货，用 6 根杜邦线接到 YD-ESP32-S3，当晚上屏。
> 本文记录接线、驱动、实测数据和上屏过程的坑；界面本身见 `05-ui-sim.md`。

## 1. 板子与接线

YD-ESP32-S3（ESP32-S3-WROOM-1 **N16R8**，16 MB flash + 8 MB 八线 PSRAM）。
排针共 44 脚（左右各 22），原理图在 `YD-ESP32-S3资料/YD-ESP32-S3-SCH-V1.4.pdf`。

**屏幕 8 针 → 开发板**

| 屏幕 | 板子 | 说明 |
|---|---|---|
| GND | GND（左排最下） | |
| VCC | 3V3（左排最上） | 3.3 V；不要接 5Vin |
| SCL | **GPIO12** | SPI 时钟 |
| SDA | **GPIO11** | SPI MOSI（屏只收不发，MISO 不接） |
| RES | **GPIO14** | 硬复位 |
| DC | **GPIO9** | 命令/数据 |
| CS | **GPIO10** | 片选 |
| BLK | **GPIO13** | 背光，固件拉高；以后可 PWM 调亮度 |

**不能用的引脚**（接线前必看）：

| 引脚 | 原因 |
|---|---|
| GPIO19 / GPIO20 | 原生 USB（COM3、烧写与调试都走它） |
| GPIO35 / 36 / 37 | **N16R8 的八线 PSRAM 占用**；板上引到排针只是给 N8R2 用的，R8 上接东西会启动异常 |
| GPIO26–34 | flash / PSRAM，未引出 |
| GPIO43 / 44 | UART0 ↔ CH343 |
| GPIO48 | 板载 WS2812 RGB |
| GPIO0 / 45 / 46 / 3 | strapping（0 = BOOT 键），别做上电就要求固定电平的输出 |

**其余可用**：左排 `4 5 6 7 8 15 16 17 18`，右排 `1 2 21 38 39 40 41 42 47` —— 共 18 根，
留给 6×8 键盘矩阵（14 根）刚好够。

## 2. 驱动（`firmware/main/ui_esp.c`）

| 项 | 值 |
|---|---|
| 总线 | SPI2_HOST，DMA 自动通道，`max_transfer_sz = 32 行 × 240 × 2 = 15 KB` |
| 时钟 | **40 MHz**（ST7789 写周期上限 62.5 MHz；杜邦线上先跑 40 稳定） |
| IO | `esp_lcd_new_panel_io_spi`，cmd/param 8 bit，SPI mode 0，队列深度 4 |
| 面板 | `esp_lcd_new_panel_st7789`，16 bpp，RGB 顺序，`reset_gpio_num = 14` |
| 初始化 | reset → init → **INVON** → gap(0,0) → DISPON → 背光 |
| 帧缓存 | 240×320 RGB565 ×2（前台 + 影子），各 150 KB，**PSRAM** |
| 排版缓冲区 | `UI_ENTRY_OPS`（1536）× `sizeof(cr_op)` = 18 KB，PSRAM |
| 刷新 | 逐行 `memcmp` 与影子比较 → 连续脏行合并成带 → 每带 ≤32 行一次 `draw_bitmap` |

**关键坑：字节序。** 第一版用 `LCD_RGB_DATA_ENDIAN_BIG`，屏幕点亮后"蓝色标题条变黄、深灰字变亮青"——
ST7789 默认按大端读 16 位像素，而帧缓存是 `uint16_t` 数组，SPI 先发低字节，于是每个像素高低字节被交换
（0x2AD6 蓝 → 0xD62A 黄）。改成 `LCD_RGB_DATA_ENDIAN_LITTLE` 后颜色全对（驱动会置 ST7789 的 RAMCTL 小端位）。
判据是算出来的，不是试出来的：把期望色值按字节交换再看照片采样值，三项全部对上。

## 3. 实测

| 指标 | 值 |
|---|---|
| 全屏 153 600 B 刷新 | **41.8 ms** → 3.67 MB/s ≈ 29 Mbit/s（40 MHz 的 73%，差额是 PSRAM→内部 DMA 拷贝） |
| 一帧耗时（空闲，只有光标/时钟在变） | 6.6 ms 平均（其中 4 ms 是 320 行 `memcmp` 扫 PSRAM） |
| 帧率 | ≈ 28 fps（`UI_FPS_MS = 20` + 绘制 + 刷新） |
| 启动到首帧 | 1.76 s（NVS → 池 → 面板初始化 127 ms → 色条） |
| 内存 | 帧缓存 300 KB + ops 18 KB，PSRAM 剩余 7.6 MB |

## 4. 与界面的结合

`sim/calc_ui.c` **直接编进固件**（`main/CMakeLists.txt` 里指到 `../../sim/calc_ui.c`），
仿真和真机是同一份界面代码，只有平台钩子在 `ui_esp.c`：

| 钩子 | 实现 |
|---|---|
| `ui_tick_now` | `esp_timer_get_time() / 1000` |
| `ui_engine_submit` | `cas_service_submit(expr, 0)` |
| `ui_engine_cancel` | `cas_service_cancel()` |
| `ui_engine_set_angle` | `cas_angle_mode_set(DEG/RAD)` |
| `ui_clock_text` | 返回 0（还没有 RTC，标题条只显示角度） |

**排版必须在 worker 核上做**：`cas_service` 新增第二个回调 `cas_service_set_result_callback()`，
在 worker 任务里、下一道题能改原子图之前调用 `cas_render(cas_last_result(), ...)`，把 `cr_op` 写进互斥保护的槽位；
UI 任务只负责复制像素并 `ui_engine_result()`。这样 UI 核永远不碰引擎堆。

## 5. 串口键盘（临时键盘，真键盘未装）

设备把串口字节当按键（`ui_esp_serial_key()`），`Ctrl-]` 在"屏幕"和"REPL"之间切换：

| 字节 | 按键 | 0x 值 |
|---|---|---|
| `\r` | ENTER | 0D |
| 8 / 127 | BACKSPACE | 08 / 7F |
| `ESC [ A/B/C/D` | ↑ ↓ → ← | 1B 5B 41… |
| `\t` | F4 历史 | 09 |
| Ctrl-A | AC | 01 |
| Ctrl-D | DELETE | 04 |
| Ctrl-G | DEG/RAD | 07 |
| Ctrl-L | 清输入行 | 0C |
| Ctrl-V | VIEW 全屏 | 16 |
| Ctrl-C / ESC | 取消 | 03 / 1B |
| Ctrl-O | 应用菜单（主页 ⇄ 计算器） | 0F |
| Ctrl-N | F2（绘图 POLAR / 文件重扫） | 0E |
| Ctrl-B | F3（绘图 PARAM） | 02 |
| Ctrl-] | 屏幕 ⇄ REPL | 1D |

ESC 单独按下要等 40 ms 才认定为 ESC（否则没法区分方向键的 `ESC [`）；这个超时在 UI 任务里处理。

**Ctrl-O 在两种模式下都生效**（第一版只在屏幕模式下认，串口助手停在 REPL 时按 Ctrl-O 毫无反应——
用户就是这么撞上的）。其余控制键仍只在屏幕模式下当按键用，REPL 里它们是普通控制字节。
需要从主机直接切屏时用 REPL 命令 `:app cas|home|plot|files|script`。

## 6. 串口助手 `tools/serial_helper.py`

双击 `run_serial.bat` 或 `py tools/serial_helper.py [--connect COM3]`。

- 顶部：串口/波特率、连接、**按键去向**（屏幕 / REPL）与 `Ctrl-]` 切换按钮。
- 中间左：接收区（UTF-8、剔除 `\x1e` 提示标记、自动滚动、保存日志）。
- 中间右：与仿真一致的 **5×8 虚拟键盘** + `:mem` `:help` `:gc` `:test 3` `:ui` `:deg` `:rad` `:cancel` 快捷命令
  （命令会自动先切到 REPL）。
- 键盘上方两排按钮：**应用**（计算器 / 主页 / 绘图 / 文件 / 脚本，走 `:app`，切完自动把按键交回屏幕）
  和 **绘图**（FUNC / POLAR / PARAM / MENU）。窗口里任意位置按 **Ctrl-O** 等于 MENU 键。
- 底部：发送框（↑↓ 翻历史，Ctrl-Enter 发送；屏幕模式下显示 `[屏幕] 表达式` 的本地回显，因为屏幕本身不回显）。

命令行自检（不开窗口）：

`@
py tools/serial_helper.py --selftest COM3    # 发 7*6，收到 42 则 ok
py tools/serial_helper.py --send COM3 "2+2"  # 发一条并打印回复
`@

**坑：打开串口时 DTR/RTS 会把板子按复位。** 2026-12-13 补测（固件加了 `:uptime`）：
普通 `Serial("COM3")` 打开后 uptime 从 20 755 ms 掉到 5 518 ms——每次连接都重启了芯片、屏上内容全丢；
改成先建空对象、设 `dtr = False / rts = False` 再 `open()`，同样两次连接 uptime 从 5 491 ms 升到 10 779 ms，不再复位。
所以 `Link.open()` 与 `tools/fb_grab.py` 都按这个顺序开串口，关闭前也先把两条线拉低。
（早先"直接打开不会复位"的结论是错的，那次多半恰好没观察到。）

## 7. 待办

- [ ] 真实按键矩阵（6×8，二极管隔离）接 `ui_key()`，替掉串口键盘
- [ ] 背光 PWM 调亮度 + 自动息屏
- [ ] RTC/NTP 给标题条时钟（`ui_clock_text()` 现在返回 0）
- [ ] 脏行扫描换掉整屏 `memcmp`（每帧 4 ms）
- [ ] 40 MHz → 62 MHz 的稳定性测试（杜邦线换排线后再试）
