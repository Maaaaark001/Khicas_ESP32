# Eigenmath 方案归档（已弃用）

自 2026-12-15（M5）起，本项目主线切换为 **KhiCAS / giac**：
`ti-ce-main`（KhiCAS 外壳）+ `giac-port`（giac 内核）+ `firmware/components/ce_port`（CE OS 层）+ `lodepng`。
Eigenmath（C 版 CAS + 自建 UI/仿真）方案已整体归档到本目录，**不再参与构建，也不再维护**。

当前主线入口：

- 固件：`firmware/`（唯一入口 `main/app_main.c` → `khicas_start()`）
- 上游副本：`ti-ce-main/`、`giac-port/`（上游参考 `giac-ref/`）、`lodepng-master/`
- 补丁：`patches/_pNN.py`
- 工具：`tools/`（`khicas_link.py`、`khicas_helper.py`、`verify_khicas.py`、`bench_khicas.py`）
- 文档：`教程.md`、`docs/research/giac-port-audit.md`、`docs/research/esp32-speed-optimization.md`
- 输出：`logs/`（仅保留验证报告与基准 JSON/截图）

## 归档内容

| 路径 | 原位置 | 说明 |
|---|---|---|
| `eigenmath-main/` | 根目录 | Eigenmath 上游源码参考（只读） |
| `cas_core/` | `firmware/components/cas_core/` | Eigenmath 内核拷贝 + 补丁 |
| `cas_port/` | `firmware/components/cas_port/` | 平台层、`cas_render.c` 表达式排版器、字库数据 |
| `host/` | 根目录 `host/` | PC 回归（`cas_host_main.c`、`cas_port_host.c`、bench） |
| `sim/` | 根目录 `sim/` | PC 界面仿真（`calc_ui.c`、`ui_apps.c`、`ui_plot.c`、`sim_win32.c`） |
| `app/` | `legacy/eigenmath-app/` | 旧固件应用层（`console.c`、`cas_service.c`、`storage.c`、`ui_esp.c`） |
| `tools/` | 原 `tools/` 中 Eigenmath 工具 | `patch_core.py`、`gen_font.py`、`render_test.c`、`build_host.sh`、`build_sim.sh`、`run_sim.sh`、`serial_helper.py`、`serial_repl.py`、`fb_grab.py` 等 |
| `docs/` | 原 `docs/00-plan..07-apps`、`docs/ux/`、`docs/research/hp-prime-ui.md` | Eigenmath 时代的规划、移植、双核、界面、上板、显示、应用文档与 HP Prime UI 调研 |
| `ux/` | 原 `logs/ux/` | HP Prime 手册文本与 UI 截图（研究资料） |
| `run_sim.bat`、`run_serial.bat` | 根目录 | Eigenmath 仿真 / 串口助手启动脚本 |

说明：归档时已删除 `host/build`、`sim/build` 等编译产物，源码与脚本可直接查阅；
`docs/research/giac-port-audit.md` §1–§8 记录了最初把 giac 与 Eigenmath 对比评估的背景。
