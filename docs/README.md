# 文档索引

本项目现在的唯一 CAS 引擎是 **KhiCAS / giac**（`ti-ce-main` + `giac-port` + `firmware/components/ce_port`）。
Eigenmath 方案已归档到 `archive/eigenmath/`（其文档与源码一并保留，不再构建）。

| 文档 | 内容 |
|---|---|
| [`../教程.md`](../教程.md) | 用户教程：硬件接线、构建烧写、界面/按键、串口协议、逐函数语法与实测示例、验证与基准、FAQ |
| [`research/giac-port-audit.md`](research/giac-port-audit.md) | giac/KhiCAS 移植可行性评估（§1–§8，历史）与上板排错实录（§9；§9.12 为 2026-12-17 放宽 XLIGHT/完整词法表，§9.21 为 _p47 高级绘图/Graphest/数值扩展，§9.22 为 _p48 单页启动器/2D 多曲线与轴刻度/采样表/热图/3D 标签修复，§9.23 为 _p49 Graphest 底栏遮挡/轴标签快速修复，§9.24 为 _p50 2D 缩放/平移重采样与 Graphest 菜单/光标/精度设置） |
| [`research/netlib-cas-roadmap.md`](research/netlib-cas-roadmap.md) | Netlib 与高级 CAS 功能调研（2026-12-19）：Cephes lmdif/lsq、复数 polylog、kolmogorov 等候选优先级，giac 现有/缺失命令核对，移植路线与来源；_p45 随机/复数高精度/3D 进展见审计 §9.19，_p46–_p50 进展见 §9.20–§9.24 |
| [`research/cas-comparison-2026-12-20.md`](research/cas-comparison-2026-12-20.md) | **2026-12-20 _p50 更新**：KhiCAS@ESP32-S3 与 TI-Nspire CX II CAS / Casio ClassPad II / HP Prime / HP 50g 的能力矩阵，2D 多曲线/轴刻度/游标、表图/热图/3D/Graphest/Data 与数值现状，以及仍未完成的高级功能路线图 |
| [`research/graphest-port.md`](research/graphest-port.md) | **2026-12-20 _p50**：Graphest Rust 参考算法的 C++17 裁剪移植、区间算术/三值细分、252×156 逐像素 truth map 与 1–4 px 精度、五键菜单/窗口数值编辑/公式光标/示例、最多 4 条关系分色/轴刻度、底栏避让与轴名位置修复、支持语法与限制（未编译 Rust） |
| [`research/esp32-speed-optimization.md`](research/esp32-speed-optimization.md) | ESP32-S3 硬件盘点、加速方案与实施结果（§0） |
| [`../archive/wifi-web/README.md`](../archive/wifi-web/README.md) | v0.2 归档：SoftAP/STA、网页计算器、WebSocket 屏幕协议、文件上传与 OTA、分区布局、恢复步骤（WiFi 背光闪烁问题） |

## 相关目录

| 目录 | 作用 |
|---|---|
| `firmware/` | ESP-IDF 固件工程（`main/app_main.c`、`components/khicas`、`ce_port`、`ce_ui`、`lodepng`） |
| `ti-ce-main/` | KhiCAS 外壳（含 `tommath`） |
| `giac-port/` | giac 内核工作副本；`giac-ref/` 为未改动上游参考 |
| `lodepng-master/` | 截屏 PNG 编码库上游源码 |
| `patches/` | 上游（giac-port / ti-ce-main）幂等补丁 `_pNN.py` |
| `tools/` | `khicas_link.py`、`khicas_helper.py`（根目录 `run_helper.bat` 双击启动）、`verify_khicas.py`、`bench_khicas.py`、`gen_ui_font.py`、`giac-host/`（主机实验桩） |
| `logs/` | 验证报告 `verify_report.json`、`verify/*.png`（含 Studio 自动化截图 `ui_studio_*.png`、2D 数学/多行输入截图 `ui_math_*.png` 与主题化菜单截图 `ui_menu_*.png`）、基准 `bench_khicas.json`、`probe_extra.json`、Studio 截图 `ui_*.png` |
| `archive/eigenmath/` | 已弃用的 Eigenmath 方案（源码、host、sim、旧文档） |
