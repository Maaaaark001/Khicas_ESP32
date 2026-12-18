# KhiCAS CE 网络计算器（WiFi Web / WebSocket / OTA）

固件 `0.2.0` 在 KhiCAS 之外增加 `ce_ui`（启动器/设置/主题/状态栏）和 `ce_web`（WiFi、HTTP、WebSocket 屏幕镜像、文件上传、OTA）。

## 1. 连接

- 首次启动进入 **SoftAP**：SSID `Calc-AP`，**无密码开放**，设备地址 `192.168.4.1`。
- 电脑/手机连接该热点后打开 `http://192.168.4.1/`（页面为 Flash 内嵌 gzip HTML，约 17 KB）。
- 热点名称/密码保存在 NVS 命名空间 `ce_web`，可在网页“设置 → 网络”或设备“设置 → WiFi”里改；AP 密码留空为开放热点，填 8 位以上切换为 WPA2。旧固件保存的 `khicas1234` 会自动迁移为空（开放热点）。
- 可选 **STA**：在网页设置里填写路由器 SSID/密码，应用后设备重启 WiFi；获得 IP 后页面会显示地址。STA 连接成功后自动启动 SNTP（`pool.ntp.org`）。
- 设备没有内置 mDNS 组件，请直接使用 IP 访问；热点模式下固定为 `192.168.4.1`。

## 2. 网页界面

- 计算器外观：TI-84 Plus CE 风格外壳、320×240 像素化 LCD、F1–F5 软键、完整 50 键 + 导航区。
- 按键：鼠标/触摸点按；方向、数字、DEL 长按连发；`2nd` / `alpha` 为粘滞修饰键，对下一键生效；顶排 F1–F5 映射 F1–F5 / F6–F10 / F11–F15。
- 电脑键盘：数字、运算符、Enter、Backspace=DEL、Esc=CLEAR、方向键、F1–F5=软键；字母直接发送字符；Shift+F1..F5 发 2nd 功能。
- 右侧面板：
  - **连接**：固件版本、AP/STA、IP、RSSI、客户端数、设备时间、存储、主题、内部/PSRAM 堆；返回启动器、请求完整画面、同步浏览器时间、直接输入表达式。
  - **文件**：上传 `.py` 脚本、`.8xv` AppVar 等（≤4 MB），列表、下载、删除；文件落在 `/storage`，KhiCAS 的 PRGM/文件菜单可直接使用。
  - **固件**：上传 `firmware/build/calc.bin` 执行 A/B OTA，成功后设备自动重启并切换启动分区。
  - **设置**：WiFi 模式、热点/路由器凭据、主题、自动息屏、状态栏开关、手动/浏览器对时。
- 连接状态显示在顶部状态条；WebSocket 断开后按 0.5 s → 5 s 指数退避自动重连；每 2 s ping/pong 显示延迟。

## 3. 屏幕镜像协议

WebSocket 端点 `ws://<ip>:81/ws`（独立于 80 端口的 HTTP 服务器，因此 WebSocket 连接期间文件上传、设置和 OTA 仍然可用）。客户端发送文本 JSON：

```json
{"t":"key","k":30201}          // 直接推入 KEY_* 键码（KhiCAS k_defs.h）
{"t":"ping","id":7}            // 服务端回 {"t":"pong","id":7,"ms":...}
{"t":"time","epoch":1766000000} // 同步设备时间
{"t":"full"}                     // 请求完整画面
```

服务端发送二进制帧（多字节小端）：

```
偏移  长度  内容
0     4     ASCII 'CES1'
4     1     type = 1（屏幕）
5     1     rows = 16（每条带行数）
6     1     nbands（本帧条带数，完整帧=15）
7     1     flags，bit0=完整帧
8     2     palette 条目数 = 128
10    2     保留 0
12    384   RGB888 调色板（128×3；索引 ≥128 按 idx&127 映射）
396   ...   每条带：1 字节条带号（0..14）+ 16×320 字节 8 位索引
```
完整帧固定 `12 + 384 + 15*(1+5120) = 77,211` 字节；之后只推送有变化（`memcmp` 脏带检测）的 16 行条带。

## 4. HTTP API 快速参考

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/` | 内嵌 gzip 网页 |
| GET | `/api/status` | 固件、WiFi、时间、主题、堆、存储、运行时间 JSON |
| GET/POST | `/api/time` | 读取/设置 Unix 时间（`{"epoch":...}`） |
| GET/POST | `/api/settings` | 主题 0/1/2、息屏秒数、状态栏开关 |
| GET/POST | `/api/wifi` | 读取配置/保存 AP、STA 配置并异步应用 |
| GET | `/api/files` | `/storage` 文件列表和剩余空间 |
| POST | `/api/files?name=<file>` | 请求体为文件原始字节（≤4 MB） |
| DELETE | `/api/files?name=<file>` | 删除文件 |
| GET | `/api/file?name=<file>` | 下载文件 |
| POST | `/api/ota` | 请求体为 `calc.bin`，写 OTA 分区并重启 |

文件名只允许字母、数字、`.`、`_`、`-`，长度 1..47。

## 5. 分区与 OTA

`firmware/partitions.csv`（16 MB Flash）：

```
nvs      0x9000   0x6000
phy_init 0xf000   0x1000
otadata  0x10000  0x2000
ota_0    0x20000  0x480000  (4.5 MB)
storage  0x4A0000 0x6E0000  (~6.9 MB)
ota_1    0xB80000 0x480000  (4.5 MB)
```

当前 `calc.bin` 约 4.2 MB（含 WiFi/HTTP/KhiCAS），两个 OTA 槽各 4.5 MB。通过网页 OTA 上传 `firmware/build/calc.bin`（不是 merge 整片镜像）；上传完成后设备切到另一槽并重启。旧的单 factory 分区布局升级到本布局后，storage 偏移改变，原有 `/storage` 文件需重新上传（首次切换时）。

## 6. 其他优化

- 截屏：`ce_screen_snapshot()` 在短锁内复制 8 位帧缓冲和主题调色板，PNG 编码在锁外完成，避免阻塞屏幕刷新。
- 时间：`ce_time` 维护 1 Hz RTC 任务、NVS 持久化、SNTP、浏览器/串口对时。串口控制字节 `0x1f` + 8 字节小端 Unix 时间戳（uint64）由 `tools/khicas_link.py` 的 `sync_time()` 发送。
- 显示：`CONFIG_CE_LCD_SPI_FREQ_MHZ` 默认 80，`CONFIG_CE_LCD_BAND_ROWS` 默认 32（`firmware/components/ce_port/Kconfig.projbuild`）；如遇信号完整性问题可在 `idf.py menuconfig` 降到 40/16 验证。
- 背光：GPIO13 仅做开/关（`boot_TurnOff()`/输入唤醒），**不做 PWM 调光**；原亮度设置项已移除。
- 验证：`python tools/verify_khicas.py --port COM3` 默认运行 A/B/C 本地组，`--groups A,B` 只跑设备与 CAS，`--all` 额外跑 D（AnySearch 联网）；网络计算器有 `python tools/test_web_calc.py --host 192.168.4.1`（需主机能连上设备热点/局域网）。

## 7. 安全说明

该项目默认在本地热点提供无认证的 HTTP/OTA 接口，适用于个人实验设备；不要把端口暴露到不可信网络。可在网页设置里为热点填写 8 位以上密码以启用 WPA2。
