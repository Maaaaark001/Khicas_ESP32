# 文档索引

本项目现在的唯一 CAS 引擎是 **KhiCAS / giac**（`ti-ce-main` + `giac-port` + `firmware/components/ce_port`）。
Eigenmath 方案已归档到 `archive/eigenmath/`（其文档与源码一并保留，不再构建）。

| 文档 | 内容 |
|---|---|
| [`../教程.md`](../教程.md) | 用户教程：硬件接线、构建烧写、界面/按键、串口协议、逐函数语法与实测示例、验证与基准、FAQ |
| [`research/giac-port-audit.md`](research/giac-port-audit.md) | giac/KhiCAS 移植可行性评估（§1–§8，历史）与上板排错实录（§9；§9.12 为 2026-12-17 放宽 XLIGHT/完整词法表） |
| [`research/esp32-speed-optimization.md`](research/esp32-speed-optimization.md) | ESP32-S3 硬件盘点、加速方案与实施结果（§0） |

## 相关目录

| 目录 | 作用 |
|---|---|
| `firmware/` | ESP-IDF 固件工程（`main/app_main.c`、`components/khicas`、`ce_port`、`lodepng`） |
| `ti-ce-main/` | KhiCAS 外壳（含 `tommath`） |
| `giac-port/` | giac 内核工作副本；`giac-ref/` 为未改动上游参考 |
| `lodepng-master/` | 截屏 PNG 编码库上游源码 |
| `patches/` | 上游（giac-port / ti-ce-main）幂等补丁 `_pNN.py` |
| `tools/` | `khicas_link.py`、`khicas_helper.py`（根目录 `run_helper.bat` 双击启动）、`verify_khicas.py`、`bench_khicas.py`、`giac-host/`（主机实验桩） |
| `logs/` | 验证报告 `verify_report.json`、`verify/*.png`、基准 `bench_*.json`、`probe_extra.json` |
| `archive/eigenmath/` | 已弃用的 Eigenmath 方案（源码、host、sim、旧文档） |
