#!/usr/bin/env python3
"""KhiCAS 上位机助手 — TI-84 Plus CE 风格虚拟键盘 + 串口终端 + AnySearch.

功能：
  * 左侧按 TI-84 Plus CE 的黑机身配色、布局、按键比例（取自 CEmu 的
    keypad 几何：162x238 基准、五列科学键盘、右上圆形方向键）绘制 Canvas
    虚拟键盘；2nd / alpha 修饰键支持二次功能与字母功能。
  * 右侧可连接 ESP32 串口：发送按键、实时/手动截屏（设备端 lodepng PNG
    压缩，几 KB）、查看表达式结果镜像（固件 #KRES 行）、串口日志。
  * 外部键盘串口输入：窗口焦点不在输入框时，直接打字/方向键/F1-F12/
    Backspace/Enter/Esc 等会转发为设备按键；Ctrl+S 截屏。
  * 联网搜索标签页集成 C:\\Users\\Administrator\\.dsh\\skills\\anysearch。

运行： python tools/khicas_helper.py
      python tools/khicas_helper.py --selftest
"""
import argparse
import os
import queue
import re
import subprocess
import sys
import threading
import time
import tkinter as tk
from tkinter import ttk, messagebox

from PIL import Image, ImageTk

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from khicas_link import KEYS, KhiCasLink, find_port  # noqa: E402
from serial.tools import list_ports  # noqa: E402

ANYSEARCH_CLI = os.environ.get(
    "ANYSEARCH_CLI",
    r"C:\Users\Administrator\.dsh\skills\anysearch\scripts\anysearch_cli.py",
)

# ---------------------------------------------------------------------------
# TI-84 Plus CE 键盘布局（基准坐标 162x238，与 CEmu keypadwidget.cpp 一致）
# ---------------------------------------------------------------------------
# 动作格式：(kind, value)
#   kind='b'  -> 原始字节序列（特殊键/控制键，KEYS 里查表）
#   kind='t'  -> 文本，逐字节限速发送（函数名/字符，KhiCAS 会当按键处理）
#   kind='m'  -> 修饰键（'shift' 或 'alpha'）
#   kind=None -> 无动作（如 ON/OFF）
def _B(v):
    if isinstance(v, str):
        v = KEYS[v]
    return ("b", v)


def _T(v):
    return ("t", v)


def _M(v):
    return ("m", v)


KEYS_DEF = []


def _key(kid, x, y, w, h, kind, label, second="", alpha="",
         prim=None, sec=None, alph=None, font=None):
    KEYS_DEF.append({
        "id": kid, "x": x, "y": y, "w": w, "h": h, "kind": kind,
        "label": label, "second": second, "alpha": alpha,
        "prim": prim, "sec": sec, "alph": alph, "font": font,
    })


def build_keypad():
    # 顶排 5 个图形键（浅灰）
    _key("y=", 18, 14, 18, 9, "light", "y=", "stat plot", "f1",
         _B("f1"), _B("f6"), _B("f11"), 10)
    _key("window", 45, 14, 18, 9, "light", "window", "tblset", "f2",
         _B("f2"), _B("f7"), _B("f12"), 8)
    _key("zoom", 72, 14, 18, 9, "light", "zoom", "format", "f3",
         _B("f3"), _B("f8"), _B("f13"), 9)
    _key("trace", 99, 14, 18, 9, "light", "trace", "calc", "f4",
         _B("f4"), _B("f9"), _B("f14"), 9)
    _key("graph", 126, 14, 18, 9, "light", "graph", "table", "f5",
         _B("f5"), _B("f10"), _B("f15"), 9)

    # 编辑 / 菜单 / 方向区
    _key("2nd", 18, 37, 18, 12, "2nd", "2nd", prim=_M("shift"))
    _key("mode", 45, 37, 18, 12, "dark", "mode", "quit", prim=_B("setup"), sec=_B("quit"))
    _key("del", 72, 37, 18, 12, "dark", "del", "ins", prim=_B("del"), sec=_B("ins"))
    _key("on", 18, 205, 18, 12, "dark", "on", "off", prim=None, sec=None)
    _key("sto", 18, 184, 18, 12, "dark", "sto→", "rcl", "X",
         _B("sto"), _B("ans"), _T("X"), 10)
    _key("ln", 18, 184 - 21, 18, 12, "dark", "ln", "eˣ", "S",
         _T("log("), _T("exp("), _T("S"))
    _key("log", 18, 142, 18, 12, "dark", "log", "10ˣ", "N",
         _T("log10("), _T("10^("), _T("N"))
    _key("sq", 18, 121, 18, 12, "dark", "x²", "√", "I",
         _T("^2"), _T("sqrt("), _T("I"))
    _key("inv", 18, 100, 18, 12, "dark", "x⁻¹", "matrix", "D",
         _T("^-1"), _B("matrix"), _T("D"))
    _key("math", 18, 79, 18, 12, "dark", "math", "test", "A",
         _B("symb"), _B("symb"), _T("A"))
    _key("alpha", 18, 58, 18, 12, "alpha", "alpha", "A-lock", prim=_M("alpha"))
    _key("xton", 45, 58, 18, 12, "dark", "X,T,θ,n", "link",
         _T("x"), None, None, 8)
    _key("stat", 72, 58, 18, 12, "dark", "stat", "list",
         _B("stats"), _B("list"))
    _key("apps", 45, 79, 18, 12, "dark", "apps", "angle", "B",
         _B("matrix"), _B("matrix"), _T("B"))
    _key("prgm", 72, 79, 18, 12, "dark", "prgm", "draw", "C",
         _B("prgm"), _B("f15"), _T("C"))
    _key("vars", 99, 79, 18, 12, "dark", "vars", "distr",
         _B("vars"), _B("stats"))
    _key("clear", 126, 79, 18, 12, "dark", "clear",
         prim=_B("exit"), sec=_B("ac"))

    # 科学键 6 行 x 5 列
    _key("sin", 45, 100, 18, 12, "dark", "sin", "sin⁻¹", "E",
         _T("sin("), _T("asin("), _T("E"))
    _key("cos", 72, 100, 18, 12, "dark", "cos", "cos⁻¹", "F",
         _T("cos("), _T("acos("), _T("F"))
    _key("tan", 99, 100, 18, 12, "dark", "tan", "tan⁻¹", "G",
         _T("tan("), _T("atan("), _T("G"))
    _key("pow", 126, 100, 18, 12, "dark", "^", "π", "H",
         _T("^"), _T("pi"), _T("H"))

    _key("comma", 45, 121, 18, 12, "dark", ",", "EE", "J",
         _T(","), _T("E"), _T("J"))
    _key("lpar", 72, 121, 18, 12, "dark", "(", "{", "K",
         _T("("), _T("{"), _T("K"))
    _key("rpar", 99, 121, 18, 12, "dark", ")", "}", "L",
         _T(")"), _T("}"), _T("L"))
    _key("div", 126, 121, 18, 12, "light", "÷", "e", "M",
         _T("/"), _T("e"), _T("M"))

    # 数字区（浅灰）
    digits = [
        ("7", 45, 142, "u", "O", "Y7"), ("8", 72, 142, "v", "P", "Y8"),
        ("9", 99, 142, "w", "Q", "Y9"),
        ("4", 45, 165, "L4", "T", "Y4"), ("5", 72, 165, "L5", "U", "Y5"),
        ("6", 99, 165, "L6", "V", "Y6"),
        ("1", 45, 188, "L1", "Y", "Y1"), ("2", 72, 188, "L2", "Z", "Y2"),
        ("3", 99, 188, "L3", "θ", "Y3"),
        ("0", 45, 211, "catalog", "_", None),
    ]
    for label, x, y, second, alpha, alpha_action in digits:
        if label == "0":
            sec = _B("catalog")
            alph = _T("_")
        else:
            sec = _T(second if alpha_action is not None else second)
            # keytostring() maps 2nd+1..9 to Y1..Y9
            sec = _T("Y" + label)
            alph = _T(alpha if alpha != "θ" else "theta")
        _key("num" + label, x, y, 18, 14, "light", label, second, alpha,
             _T(label), sec, alph, 12)
    _key("dot", 72, 211, 18, 14, "light", ".", "i", ":",
         _T("."), _T("i"), _T(":"), 12)
    _key("neg", 99, 211, 18, 14, "light", "(-)", "ans", "?",
         _T("-"), _B("ans"), _T("?"), 10)

    # 右列运算符
    _key("mul", 126, 142, 18, 12, "light", "×", "[", "R",
         _T("*"), _T("["), _T("R"))
    _key("sub", 126, 163, 18, 12, "light", "−", "]", "W",
         _T("-"), _T("]"), _T("W"))
    _key("add", 126, 184, 18, 12, "light", "+", "mem", '"',
         _T("+"), _B("vars"), _T('"'))
    _key("enter", 126, 205, 18, 12, "light", "enter", "entry", "solve",
         _B("enter"), _B("enter"), _B("solve"), 8)

    # 方向键圆盘：中心 (121,53)，外方 35x35，内方 16x16
    for kid, label in (("up", "▲"), ("down", "▼"), ("left", "◀"), ("right", "▶")):
        _key(kid, 103, 35, 35, 35, "arrow", label, prim=_B(kid))


build_keypad()


def rounded_rect_points(x1, y1, x2, y2, r):
    "Polygon points approximating a rounded rectangle."
    import math
    pts = []
    # top-left, top-right, bottom-right, bottom-left arcs
    centers = [(x1 + r, y1 + r, 180), (x2 - r, y1 + r, 270),
               (x2 - r, y2 - r, 0), (x1 + r, y2 - r, 90)]
    for cx, cy, start in centers:
        for i in range(7):
            a = math.radians(start + i * 15)
            pts.extend((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


# ---------------------------------------------------------------------------
# 串口工作线程
# ---------------------------------------------------------------------------
class SerialWorker(threading.Thread):
    def __init__(self, out_q):
        super().__init__(daemon=True)
        self.cmds = queue.Queue()
        self.out = out_q
        self.link = None
        self.buf = b""
        self.linear = True

    def post(self, kind, *args):
        self.cmds.put((kind, args))

    def emit(self, kind, *args):
        self.out.put((kind, args))

    def run(self):
        while True:
            try:
                kind, args = self.cmds.get(timeout=0.04)
            except queue.Empty:
                self.pump()
                continue
            try:
                self.handle(kind, args)
            except Exception as e:
                self.emit("error", "%s: %s" % (kind, e))
            self.pump()

    def handle(self, kind, args):
        if kind == "open":
            self.close_link()
            port = args[0]
            self.link = KhiCasLink(port)
            self.link.open()
            self.buf = b""
            self.link.write(b"\x1c")   # force 1-D linear input
            self.linear = True
            time.sleep(0.1)
            self.link.drain(0.1)
            self.emit("connected", port)
        elif kind == "close":
            self.close_link()
            self.emit("disconnected")
        elif kind == "send_bytes":
            if self.link:
                self.link.write(args[0])
        elif kind == "send_text":
            if self.link:
                for ch in args[0].encode("utf-8"):
                    self.link.write(bytes([ch]))
                    time.sleep(0.05)
        elif kind == "send_key":
            if self.link:
                data = args[0]
                self.link.write(data)
                time.sleep(0.03)
        elif kind == "send_expr":
            if self.link:
                expr = args[0]
                for ch in expr.encode("utf-8"):
                    self.link.write(bytes([ch]))
                    time.sleep(0.05)
                self.link.write(b"\r")
                if not self.linear:
                    time.sleep(0.22)
                    self.link.write(b"\r")
                self.emit("sent", expr)
        elif kind == "set_linear":
            self.linear = bool(args[0])
            if self.link:
                self.link.write(b"\x1c" if self.linear else b"\x1e")
        elif kind == "screenshot":
            if not self.link:
                self.emit("status", "未连接")
                return
            im, info = self.link.screenshot()
            self.emit("screen", im, info)
        elif kind == "reset":
            if self.link:
                self.link.reset()
                self.link.write(b"\x1c")
                self.buf = b""
                self.emit("status", "已复位")

    def close_link(self):
        if self.link:
            try:
                self.link.close()
            except Exception:
                pass
            self.link = None

    def pump(self):
        if not self.link or not self.link.ser:
            return
        try:
            n = self.link.ser.in_waiting
            if not n:
                return
            data = self.link.ser.read(n)
        except Exception:
            return
        self.buf += data
        while b"\n" in self.buf:
            line, self.buf = self.buf.split(b"\n", 1)
            line = line.replace(b"\r", b"")
            if line.startswith(b"#KRES\t"):
                parts = line.split(b"\t", 2)
                if len(parts) == 3:
                    self.emit("result",
                              parts[1].decode("utf-8", "replace"),
                              parts[2].decode("utf-8", "replace").strip())
            elif line.startswith(b"#KPNG"):
                pass
            elif line.strip():
                txt = line.decode("utf-8", "replace")
                if not txt.startswith("#"):
                    self.emit("serline", txt)


# ---------------------------------------------------------------------------
# 界面
# ---------------------------------------------------------------------------
def action_to_command(act):
    if not act:
        return None
    kind, val = act
    if kind == "b":
        return ("send_key", val)
    if kind == "t":
        return ("send_text", val)
    return None


class HelperApp:
    SCALE = 3
    PAD = 17

    def __init__(self, root):
        self.root = root
        root.title("KhiCAS 计算器助手 — TI-84 Plus CE Keypad + AnySearch")
        root.configure(bg="#1e1e1e")
        root.minsize(1120, 820)
        self.ui_q = queue.Queue()
        self.worker = SerialWorker(self.ui_q)
        self.worker.start()
        self.connected = False
        self.shift = False
        self.alpha = False
        self.alpha_lock = False
        self.screen_img = None
        self.last_screen_info = None
        self.search_busy = False
        self.item_ids = {}       # canvas item id -> key id
        self.key_items = {}      # key id -> list of canvas item ids
        self.key_data = {k["id"]: k for k in KEYS_DEF}
        self._build_ui()
        self._draw_keypad()
        self.root.after(40, self._poll)

    # ------------------------------------------------------------ UI build --
    def _build_ui(self):
        main = tk.Frame(self.root, bg="#1e1e1e")
        main.pack(fill="both", expand=True, padx=10, pady=8)

        # ---------------- left: keypad ----------------
        left = tk.Frame(main, bg="#1e1e1e")
        left.pack(side="left", fill="y", padx=(0, 10))
        tk.Label(left, text="TI-84 Plus CE 键盘", bg="#1e1e1e", fg="#f0f0f0",
                 font=("Segoe UI", 12, "bold")).pack(anchor="w")
        self.mod_label = tk.Label(left, text="修饰键: 无", bg="#1e1e1e",
                                  fg="#9ad0ff", font=("Segoe UI", 10))
        self.mod_label.pack(anchor="w", pady=(0, 4))
        W = 162 * self.SCALE + self.PAD * 2
        H = 238 * self.SCALE + self.PAD * 2
        self.canvas = tk.Canvas(left, width=W, height=H, bg="#1e1e1e",
                                highlightthickness=0, takefocus=1)
        self.canvas.pack()
        self.canvas.bind("<Button-1>", self._on_canvas_click)
        self.canvas.bind("<ButtonRelease-1>", self._on_canvas_release)
        self.canvas.bind("<Button-3>", self._on_canvas_right)

        # ---------------- right: notebook ----------------
        right = tk.Frame(main, bg="#1e1e1e")
        right.pack(side="left", fill="both", expand=True)
        self._build_topbar(right)

        nb = ttk.Notebook(right)
        nb.pack(fill="both", expand=True, pady=(6, 0))
        self.nb = nb
        tab_calc = tk.Frame(nb, bg="#252526")
        tab_search = tk.Frame(nb, bg="#252526")
        tab_help = tk.Frame(nb, bg="#252526")
        nb.add(tab_calc, text=" 屏幕 / 串口 ")
        nb.add(tab_search, text=" 联网搜索 (AnySearch) ")
        nb.add(tab_help, text=" 按键与外部键盘说明 ")
        self._build_calc_tab(tab_calc)
        self._build_search_tab(tab_search)
        self._build_help_tab(tab_help)

        # ---------------- status bar ----------------
        self.status = tk.Label(self.root, text="未连接。选择串口后点击“连接”。",
                               anchor="w", bg="#111", fg="#ccc",
                               font=("Segoe UI", 9), padx=8, pady=3)
        self.status.pack(fill="x", side="bottom")

        self.root.bind("<KeyPress>", self._on_pc_key)
        self.canvas.focus_set()

    def _build_topbar(self, parent):
        bar = tk.Frame(parent, bg="#1e1e1e")
        bar.pack(fill="x")
        tk.Label(bar, text="串口", bg="#1e1e1e", fg="#ddd").pack(side="left")
        self.port_var = tk.StringVar()
        self.port_cb = ttk.Combobox(bar, textvariable=self.port_var, width=15)
        self.port_cb.pack(side="left", padx=4)
        self._refresh_ports()
        ttk.Button(bar, text="刷新", width=5, command=self._refresh_ports).pack(side="left")
        self.btn_conn = ttk.Button(bar, text="连接", command=self._toggle_connect)
        self.btn_conn.pack(side="left", padx=(8, 2))
        ttk.Button(bar, text="复位", width=6, command=self._do_reset).pack(side="left", padx=2)
        ttk.Button(bar, text="截屏 (PNG)", command=self._do_screenshot).pack(side="left", padx=(8, 2))
        self.linear_var = tk.BooleanVar(value=True)
        ttk.Checkbutton(bar, text="线性输入(关2D历史)", variable=self.linear_var,
                        command=self._on_linear_toggle).pack(side="left", padx=(8, 0))
        tk.Label(bar, text="COM3 / 原生USB", bg="#1e1e1e", fg="#777",
                 font=("Segoe UI", 8)).pack(side="left", padx=6)

    def _build_calc_tab(self, parent):
        top = tk.Frame(parent, bg="#252526")
        top.pack(fill="x", padx=8, pady=6)
        self.screen_label = tk.Label(
            top, bg="#111", fg="#888", width=64, height=24,
            text="点击“截屏 (PNG)”查看计算器屏幕\n(设备端 lodepng 压缩，≈3 KB / 0.7 s)")
        self.screen_label.pack(side="left")
        side = tk.Frame(top, bg="#252526")
        side.pack(side="left", fill="both", expand=True, padx=(8, 0))
        tk.Label(side, text="发送表达式", bg="#252526", fg="#ddd",
                 font=("Segoe UI", 9, "bold")).pack(anchor="w")
        self.expr_var = tk.StringVar()
        e = ttk.Entry(side, textvariable=self.expr_var)
        e.pack(fill="x", pady=3)
        e.bind("<Return>", lambda ev: self._send_expr())
        ttk.Button(side, text="发送并回车", command=self._send_expr).pack(fill="x")
        self.info_label = tk.Label(side, text="截屏信息：—", bg="#252526",
                                   fg="#9ad0ff", justify="left", wraplength=230,
                                   font=("Segoe UI", 9))
        self.info_label.pack(anchor="w", pady=(8, 0))
        self.result_label = tk.Label(side, text="最近结果：—", bg="#252526",
                                     fg="#b5e8a0", justify="left", wraplength=230,
                                     font=("Consolas", 9))
        self.result_label.pack(anchor="w", pady=(8, 0))

        # expression keyboard passthrough hint + terminal
        mid = tk.Frame(parent, bg="#252526")
        mid.pack(fill="x", padx=8, pady=(0, 4))
        tk.Label(mid, text="串口日志 / 结果镜像 (#KRES)", bg="#252526",
                 fg="#ddd", font=("Segoe UI", 9, "bold")).pack(anchor="w")
        self.log_text = tk.Text(parent, height=10, bg="#111", fg="#d6d6d6",
                                insertbackground="#fff", font=("Consolas", 9),
                                relief="flat", wrap="word")
        self.log_text.pack(fill="both", expand=True, padx=8, pady=(0, 8))

    def _build_search_tab(self, parent):
        top = tk.Frame(parent, bg="#252526")
        top.pack(fill="x", padx=8, pady=6)
        tk.Label(top, text="查询", bg="#252526", fg="#ddd").pack(side="left")
        self.query_var = tk.StringVar()
        q = ttk.Entry(top, textvariable=self.query_var)
        q.pack(side="left", fill="x", expand=True, padx=6)
        q.bind("<Return>", lambda ev: self._do_search())
        self.search_btn = ttk.Button(top, text="联网搜索", command=self._do_search)
        self.search_btn.pack(side="left")
        top2 = tk.Frame(parent, bg="#252526")
        top2.pack(fill="x", padx=8, pady=(0, 4))
        tk.Label(top2, text="URL", bg="#252526", fg="#ddd").pack(side="left")
        self.url_var = tk.StringVar()
        u = ttk.Entry(top2, textvariable=self.url_var)
        u.pack(side="left", fill="x", expand=True, padx=6)
        ttk.Button(top2, text="提取正文", command=self._do_extract).pack(side="left")
        ttk.Button(top2, text="复制结果", command=self._copy_search).pack(side="left", padx=4)
        self.search_text = tk.Text(parent, bg="#111", fg="#e0e0e0",
                                   font=("Consolas", 9), relief="flat",
                                   wrap="word")
        self.search_text.pack(fill="both", expand=True, padx=8, pady=(0, 8))
        self.search_text.insert(
            "end", "使用 anysearch 免费工具检索（%s）。\n" % ANYSEARCH_CLI)

    def _build_help_tab(self, parent):
        txt = tk.Text(parent, bg="#111", fg="#ddd", font=("Consolas", 9),
                      relief="flat", wrap="word")
        txt.pack(fill="both", expand=True, padx=8, pady=8)
        txt.insert("end", """外部键盘串口输入（焦点不在下方输入框时生效）：
  字符 / 数字 / 运算符 -> 原样发送到设备
  Enter -> ENTER       Backspace / Delete -> DEL
  Esc   -> CLEAR/EXIT  Tab -> 右方向键
  方向键 -> 上下左右     F1..F12 -> F1..F12 (顶排 y=/window/zoom/trace/graph 对应 F1..F5)
  PageUp/PageDown -> PgUp/PgDn，Insert -> INS
  Ctrl+S -> 设备截屏

虚拟键盘：
  * 点击 2nd 再按键 -> 蓝色第二功能（如 2nd+x² 得 sqrt(，2nd+sin 得 asin(）
  * 点击 alpha 再按键 -> 绿色字母/符号功能；alpha 双击或 2nd+alpha 锁定
  * 2nd/alpha 只对下一次按键生效（锁定除外），再次点击可取消
  * 顶排 5 键发送 F1..F5（对应 KhiCAS 底部菜单 algebra/calculus/plot/chartab/File）
  * 右上圆形方向键发送上下左右

设备控制：
  * 勾选“线性输入(关2D历史)”时，连接后发送控制字节 Ctrl-\\\\ 强制 1-D 输入，
    这样外部键盘键入 1/3+1/6 不会进入 2D 分式模板；取消勾选后恢复 2D 历史。
  * 截屏走设备端 lodepng PNG 压缩：原始 76.8 KB 帧缓存压成约 3 KB PNG，
    再 base64 传输（约原 raw base64 的 1/65），刷新时间约 0.7 秒。
  * 表达式结果会以 #KRES 行镜像回串口，助手可在“最近结果/串口日志”查看。

联网搜索：
  * 集成 C:\\Users\\Administrator\\.dsh\\skills\\anysearch（免费工具），
    “联网搜索”调用 anysearch_cli.py search；“提取正文”调用 extract。
""")
        txt.configure(state="disabled")

    # ------------------------------------------------------------- keypad --
    def _draw_keypad(self):
        S, P = self.SCALE, self.PAD
        c = self.canvas
        # 机身面板
        c.create_polygon(rounded_rect_points(P - 6, P - 6, P + 162 * S + 6, P + 238 * S + 6, 24),
                         fill="#3b3b3b", outline="#5a5a5a", width=2)
        c.create_polygon(rounded_rect_points(P, P, P + 162 * S, P + 238 * S, 18),
                         fill="#191919", outline="#2c2c2c", width=1)

        for k in KEYS_DEF:
            if k["kind"] == "arrow":
                continue
            x, y, w, h = P + k["x"] * S, P + k["y"] * S, k["w"] * S, k["h"] * S
            self._draw_legends(k, x, y, w, h, S)
            ids = []
            if k["kind"] == "light":
                fill, edge, txtc, shadow = "#eeeeee", "#b9b9b9", "#202020", "#9a9a9a"
            elif k["kind"] == "2nd":
                fill, edge, txtc, shadow = "#2f5fa8", "#1c3d70", "#ffffff", "#1a365f"
            elif k["kind"] == "alpha":
                fill, edge, txtc, shadow = "#2f7d32", "#1d5220", "#ffffff", "#18401a"
            else:
                fill, edge, txtc, shadow = "#2a2a2a", "#4a4a4a", "#f0f0f0", "#0b0b0b"
            # 阴影/立体底边
            c.create_polygon(rounded_rect_points(x, y + 2, x + w, y + h + 2, 9),
                             fill=shadow, outline="")
            pid = c.create_polygon(rounded_rect_points(x, y, x + w, y + h, 9),
                                   fill=fill, outline=edge, width=1)
            ids.append(pid)
            fs = k.get("font") or 11
            if k["id"] == "2nd":
                fs = 11
            elif k["id"] == "alpha":
                fs = 10
            elif k["label"] in ("enter", "clear", "math", "vars", "prgm", "stat", "apps"):
                fs = 10
            elif len(k["label"]) >= 5:
                fs = 9
            tid = c.create_text(x + w / 2, y + h / 2, text=k["label"],
                                fill=txtc, font=("Segoe UI Semibold", fs))
            ids.append(tid)
            self.key_items[k["id"]] = ids
            for iid in ids:
                self.item_ids[iid] = k["id"]
        self._draw_arrows()

    def _draw_legends(self, k, x, y, w, h, S):
        c = self.canvas
        if k.get("second"):
            c.create_text(x + 1, y - 4.5 * S, text=k["second"], anchor="w",
                          fill="#93c3f3", font=("Segoe UI", 8))
        if k.get("alpha"):
            c.create_text(x + w - 1, y - 4.5 * S, text=k["alpha"], anchor="e",
                          fill="#a0ca1e", font=("Segoe UI", 8))

    def _draw_arrows(self):
        import math
        c = self.canvas
        S, P = self.SCALE, self.PAD
        cx, cy = P + 121 * S, P + 53 * S
        R = 17.5 * S
        r_in = 8.0 * S
        gap = 2.0 * S
        # outer light disc behind sectors
        for kid, ang, arrow in (("right", 0, 0), ("down", 90, 90),
                                ("left", 180, 180), ("up", 270, 270)):
            half = math.radians(38.4)
            a0 = math.radians(ang) - half
            a1 = math.radians(ang) + half
            pts = []
            steps = 12
            for i in range(steps + 1):
                a = a0 + (a1 - a0) * i / steps
                pts.extend((cx + R * math.cos(a), cy + R * math.sin(a)))
            for i in range(steps + 1):
                a = a1 + (a0 - a1) * i / steps
                pts.extend((cx + r_in * math.cos(a), cy + r_in * math.sin(a)))
            pid = c.create_polygon(pts, fill="#eeeeee", outline="#b0b0b0", width=1)
            # arrow triangle pointing in direction
            tx = math.cos(math.radians(ang))
            ty = math.sin(math.radians(ang))
            px, py = -ty, tx
            tipx, tipy = cx + tx * (R - gap * 2.2), cy + ty * (R - gap * 2.2)
            basex, basey = cx + tx * (r_in + gap * 1.2), cy + ty * (r_in + gap * 1.2)
            bw = 4.2 * S
            tri = [(tipx, tipy),
                   (basex + px * bw, basey + py * bw),
                   (basex - px * bw, basey - py * bw)]
            tid = c.create_polygon(tri, fill="#222222", outline="")
            self.key_items[kid] = [pid, tid]
            for iid in (pid, tid):
                self.item_ids[iid] = kid

    def _on_canvas_click(self, event):
        self.canvas.focus_set()
        items = self.canvas.find_overlapping(event.x - 1, event.y - 1,
                                             event.x + 1, event.y + 1)
        for iid in reversed(items):
            kid = self.item_ids.get(iid)
            if kid:
                self.press_key(kid)
                return "break"

    def _on_canvas_release(self, event):
        self._update_mod_display()

    def _on_canvas_right(self, event):
        # right click toggles 2nd/alpha off quickly
        self.shift = False
        self.alpha = False
        self.alpha_lock = False
        self._update_mod_display()

    def _update_mod_display(self):
        parts = []
        if self.shift:
            parts.append("2nd")
        if self.alpha or self.alpha_lock:
            parts.append("alpha(锁定)" if self.alpha_lock else "alpha")
        self.mod_label.config(text="修饰键: " + (" + ".join(parts) if parts else "无"))

    def _set_key_fill(self, kid, color):
        if kid not in self.key_items:
            return
        for iid in self.key_items[kid]:
            try:
                if self.canvas.type(iid) == "polygon":
                    self.canvas.itemconfig(iid, fill=color)
                    break
            except tk.TclError:
                pass

    def press_key(self, kid):
        k = self.key_data.get(kid)
        if not k:
            return
        # 修饰键
        if kid == "2nd":
            self.shift = not self.shift
            self._set_key_fill("2nd", "#5b9bf0" if self.shift else "#2f5fa8")
            self._update_mod_display()
            return
        if kid == "alpha":
            if self.shift:
                self.alpha_lock = not self.alpha_lock
                self.alpha = self.alpha_lock
                self.shift = False
                self._set_key_fill("2nd", "#2f5fa8")
            else:
                if self.alpha_lock:
                    self.alpha_lock = False
                    self.alpha = False
                else:
                    self.alpha = not self.alpha
            self._set_key_fill("alpha", "#58b85c" if (self.alpha or self.alpha_lock) else "#2f7d32")
            self._update_mod_display()
            return
        act = k.get("prim")
        if self.shift and k.get("sec"):
            act = k["sec"]
        elif (self.alpha or self.alpha_lock) and k.get("alph"):
            act = k["alph"]
        if act is None:
            self._status("按键 %s 在串口模式下无对应功能" % kid)
        elif act[0] == "m":
            pass
        else:
            cmd = action_to_command(act)
            if cmd:
                self.worker.post(*cmd)
        # 消耗一次性修饰
        if self.shift:
            self.shift = False
            self._set_key_fill("2nd", "#2f5fa8")
        if self.alpha and not self.alpha_lock:
            self.alpha = False
            self._set_key_fill("alpha", "#2f7d32")
        self._update_mod_display()

    # ------------------------------------------------------- serial actions --
    def _refresh_ports(self):
        ports = [p.device for p in list_ports.comports()]
        if not ports:
            ports = ["COM3"]
        self.port_cb["values"] = ports
        cur = self.port_var.get()
        if cur not in ports:
            self.port_var.set(find_port())
        if hasattr(self, "status"):
            self._status("发现串口: " + ", ".join(ports))

    def _toggle_connect(self):
        if self.connected:
            self.worker.post("close")
        else:
            port = self.port_var.get().strip() or find_port()
            self._status("正在打开 %s ..." % port)
            self.worker.post("open", port)

    def _do_reset(self):
        if self.connected:
            self.worker.post("reset")
            self._append_log("[主机] 复位设备")

    def _do_screenshot(self):
        if not self.connected:
            self._status("请先连接串口")
            return
        self._status("截屏中 ...")
        self.worker.post("screenshot")

    def _send_expr(self):
        expr = self.expr_var.get().strip()
        if not expr:
            return
        if not self.connected:
            self._status("请先连接串口")
            return
        self._append_log(">>> " + expr)
        self.worker.post("send_expr", expr)
        self.expr_var.set("")
        self.canvas.focus_set()

    def _on_linear_toggle(self):
        linear = bool(self.linear_var.get())
        self.worker.post("set_linear", linear)
        self._append_log("[主机] " + ("线性输入(1-D)" if linear else "2D 历史/模板"))
        self.canvas.focus_set()

    # ------------------------------------------------------- PC keyboard ---
    def _on_pc_key(self, event):
        w = self.root.focus_get()
        if isinstance(w, (tk.Entry, tk.Text, ttk.Entry, ttk.Combobox)):
            return None
        ks = event.keysym
        ctrl = bool(event.state & 0x4)
        if ctrl:
            if ks.lower() == "s":
                self._do_screenshot()
                return "break"
            return None
        if ks in ("Return", "KP_Enter"):
            seq = KEYS["enter"]
        elif ks in ("BackSpace", "Delete"):
            seq = KEYS["del"]
        elif ks == "Escape":
            seq = KEYS["exit"]
        elif ks == "Tab":
            seq = KEYS["right"]
        elif ks == "Up":
            seq = KEYS["up"]
        elif ks == "Down":
            seq = KEYS["down"]
        elif ks == "Left":
            seq = KEYS["left"]
        elif ks == "Right":
            seq = KEYS["right"]
        elif ks in ("Prior", "KP_Prior"):
            seq = KEYS["pgup"]
        elif ks in ("Next", "KP_Next"):
            seq = KEYS["pgdn"]
        elif ks == "Insert":
            seq = KEYS["ins"]
        elif re.fullmatch(r"F([1-9]|1[0-2])", ks):
            seq = KEYS["f" + ks[1:]]
        else:
            ch = event.char
            if ch and 32 <= ord(ch) < 127:
                if self.connected:
                    self.worker.post("send_text", ch)
                return "break"
            return None
        if self.connected:
            self.worker.post("send_key", seq)
        return "break"

    # ------------------------------------------------------------ search ---
    def _do_search(self):
        q = self.query_var.get().strip()
        if not q:
            return
        if self.search_busy:
            return
        self.search_busy = True
        self.search_btn.config(state="disabled")
        self.search_text.delete("1.0", "end")
        self.search_text.insert("end", "搜索中: %s\n" % q)
        cmd = [sys.executable, ANYSEARCH_CLI, "search", q, "--max_results", "5"]
        threading.Thread(target=self._run_anysearch, args=(cmd,), daemon=True).start()

    def _do_extract(self):
        url = self.url_var.get().strip()
        if not url or self.search_busy:
            return
        self.search_busy = True
        self.search_btn.config(state="disabled")
        self.search_text.delete("1.0", "end")
        self.search_text.insert("end", "提取正文: %s\n" % url)
        cmd = [sys.executable, ANYSEARCH_CLI, "extract", url]
        threading.Thread(target=self._run_anysearch, args=(cmd,), daemon=True).start()

    def _run_anysearch(self, cmd):
        try:
            p = subprocess.run(cmd, capture_output=True, text=True, timeout=120,
                               encoding="utf-8", errors="replace")
            out = p.stdout or ""
            if p.stderr:
                out += ("\n[stderr]\n" + p.stderr)
            if p.returncode != 0:
                out = "anysearch 退出码 %d\n%s" % (p.returncode, out)
        except Exception as e:
            out = "搜索失败: %s" % e
        self.ui_q.put(("search_done", out))

    def _copy_search(self):
        self.root.clipboard_clear()
        self.root.clipboard_append(self.search_text.get("1.0", "end-1c"))
        self._status("已复制搜索结果到剪贴板")

    # ------------------------------------------------------------ output ---
    def _append_log(self, text):
        self.log_text.insert("end", text + "\n")
        self.log_text.see("end")

    def _status(self, text):
        self.status.config(text=text)

    def _poll(self):
        try:
            while True:
                kind, args = self.ui_q.get_nowait()
                if kind == "connected":
                    self.connected = True
                    self.btn_conn.config(text="断开")
                    self._status("已连接 %s（线性输入已同步）" % args[0])
                    self._append_log("[主机] 已连接 " + args[0])
                elif kind == "disconnected":
                    self.connected = False
                    self.btn_conn.config(text="连接")
                    self._status("已断开")
                    self._append_log("[主机] 已断开")
                elif kind == "screen":
                    im, info = args
                    self.last_screen_info = info
                    if im is not None:
                        self.screen_img = ImageTk.PhotoImage(
                            im.resize((480, 360), Image.NEAREST))
                        self.screen_label.config(image=self.screen_img, text="", width=480, height=360)
                        ratio = (320 * 240 * 3 * 4 / 3) / max(1, info.get("b64_bytes", 1))
                        self.info_label.config(
                            text="截屏: PNG %d B (base64 %d B)\n耗时 %.2f s  |  相对 raw base64 缩至 1/%.0f"
                                 % (info.get("png_bytes", 0), info.get("b64_bytes", 0),
                                    info.get("seconds", 0), ratio))
                    else:
                        self.info_label.config(text="截屏失败: %s" % info.get("error"))
                elif kind == "result":
                    expr, res = args
                    self.result_label.config(text="最近结果：%s\n=> %s" % (expr, res[:200]))
                    self._append_log("#RESULT %s = %s" % (expr, res[:300]))
                elif kind == "serline":
                    self._append_log(args[0])
                elif kind == "status":
                    self._status(args[0])
                elif kind == "error":
                    self._append_log("[错误] " + args[0])
                    self._status("错误: " + args[0])
                elif kind == "search_done":
                    self.search_busy = False
                    self.search_btn.config(state="normal")
                    self.search_text.delete("1.0", "end")
                    self.search_text.insert("end", args[0])
                    self._status("搜索完成")
        except queue.Empty:
            pass
        self.root.after(40, self._poll)

    def on_close(self):
        self.worker.post("close")
        time.sleep(0.15)
        self.root.destroy()


def selftest():
    # layout sanity: every key has coordinates inside the 162x238 base
    ids = [k["id"] for k in KEYS_DEF]
    assert len(ids) == len(set(ids)), "duplicate key id"
    for k in KEYS_DEF:
        assert 0 <= k["x"] and k["x"] + k["w"] <= 162, (k["id"], k["x"], k["w"])
        assert 0 <= k["y"] and k["y"] + k["h"] <= 238, (k["id"], k["y"], k["h"])
    for req in ("y=", "window", "zoom", "trace", "graph", "2nd", "alpha",
                "mode", "del", "sto", "ln", "log", "sq", "inv", "math",
                "num0", "num9", "enter", "up", "down", "left", "right"):
        assert req in ids, req
    root = tk.Tk()
    root.withdraw()
    app = HelperApp(root)
    root.update()
    # ensure the canvas actually has drawn items
    nitems = len(app.canvas.find_all())
    assert nitems > 100, nitems
    root.destroy()
    print("khicas_helper selftest: OK (%d keys, %d canvas items)"
          % (len(ids), nitems))
    print("anysearch cli:", ANYSEARCH_CLI, os.path.exists(ANYSEARCH_CLI))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--port", default=None)
    args = ap.parse_args()
    if args.selftest:
        selftest()
        return
    root = tk.Tk()
    app = HelperApp(root)
    if args.port:
        app.port_var.set(args.port)
    root.protocol("WM_DELETE_WINDOW", app.on_close)
    root.mainloop()


if __name__ == "__main__":
    main()
