#!/usr/bin/env python3
"""serial_helper.py - a serial console built for this calculator.

The device takes the serial line as its keypad: every byte is a key press (see
firmware/main/ui_esp.c), and Ctrl-] switches the same wire back to the debug REPL.
This window gives you both, plus the keypad the PC simulator already uses, so the
screen can be driven before the real buttons exist.

    py tools/serial_helper.py                 # GUI
    py tools/serial_helper.py --selftest COM3 # headless check: send 7*6, expect 42
    py tools/serial_helper.py --send COM3 "2+2" # send one line and print the reply

Ctrl-O is the app-menu key, the 应用 row jumps straight to a screen and the 绘图 row
picks the plot mode, so the screen can be driven without chords.
"""
import argparse
import queue
import sys
import threading
import time

import serial
from serial.tools import list_ports

# ---- device protocol constants (keep in sync with firmware/main/ui_esp.c) ----
KEY_ESC = b"\x1b"
KEY_ENTER = b"\r"
KEY_BACKSPACE = b"\x08"
KEY_DELETE = b"\x04"      # Ctrl-D -> KEY_DELETE
KEY_TAB = b"\x09"         # Tab     -> F4, the history browser
KEY_AC = b"\x01"          # Ctrl-A  -> AC
KEY_CLEAR_LINE = b"\x0c"  # Ctrl-L  -> F1
KEY_DEG = b"\x07"         # Ctrl-G  -> F5, DEG/RAD
KEY_VIEW = b"\x16"        # Ctrl-V  -> full screen view
KEY_REPL = b"\x1d"        # Ctrl-]  -> toggle between the screen and the REPL
KEY_APPS = b"\x0f"        # Ctrl-O  -> the app menu; honoured in either mode
KEY_F2 = b"\x0e"          # Ctrl-N  -> F2: polar mode, or a FILES rescan
KEY_F3 = b"\x02"          # Ctrl-B  -> F3: parametric mode
ARROW_UP = b"\x1b[A"
ARROW_DOWN = b"\x1b[B"
ARROW_RIGHT = b"\x1b[C"
ARROW_LEFT = b"\x1b[D"

# 5 x 8, the same layout as the simulator keypad (sim/sim_win32.c).
KEYPAD = [
    [("CE", KEY_BACKSPACE), ("DEL", KEY_DELETE), ("HIST", KEY_TAB), ("ANS", b"last"), ("AC", KEY_AC)],
    [("sin(", b"sin("), ("cos(", b"cos("), ("tan(", b"tan("), ("ln(", b"ln("), ("log(", b"log(")],
    [("sqrt(", b"sqrt("), ("^", b"^"), ("(", b"("), (")", b")"), ("pi", b"pi")],
    [("7", b"7"), ("8", b"8"), ("9", b"9"), ("/", b"/"), ("exp(", b"exp(")],
    [("4", b"4"), ("5", b"5"), ("6", b"6"), ("*", b"*"), ("UP", ARROW_UP)],
    [("1", b"1"), ("2", b"2"), ("3", b"3"), ("-", b"-"), ("DN", ARROW_DOWN)],
    [("0", b"0"), (".", b"."), ("x", b"x"), ("+", b"+"), ("ENT", KEY_ENTER)],
    [("LEFT", ARROW_LEFT), ("RIGHT", ARROW_RIGHT), ("VIEW", KEY_VIEW), ("DEG", KEY_DEG), ("ESC", KEY_ESC)],
]

COMMANDS = [
    (":mem", ":mem"),
    (":help", ":help"),
    (":gc", ":gc"),
    (":test 3", ":test 3"),
    (":ui", ":ui"),
    (":deg", ":deg"),
    (":rad", ":rad"),
    (":cancel", ":cancel"),
]

PROMPT_MARKER = "\x1e"

# One button per screen. ":app" only parses in the REPL, so _send_app asks there and
# then hands the keys back to the screen it just opened.
APPS = [("计算器", "cas"), ("主页", "home"), ("绘图", "plot"), ("文件", "files"), ("脚本", "script")]
# Plot-screen modes (F1/F2/F3) plus the menu key, one click each.
PLOT_KEYS = [("FUNC", b"\x0c"), ("POLAR", KEY_F2), ("PARAM", KEY_F3), ("MENU", KEY_APPS)]


class Link:
    """Owns the port and one reader thread; the GUI only polls a queue."""

    def __init__(self):
        self.ser = None
        self.rx = 0
        self.tx = 0
        self.q = queue.Queue()
        self.alive = False
        self.thread = None
        self.error = None

    def open(self, port, baud=115200):
        self.close()
        # Open with both control lines low. Asserting DTR/RTS while opening drives the
        # USB-Serial-JTAG reset sequence: measured, a plain Serial(port) reboots the
        # calculator (uptime 20.8 s -> 5.5 s), while this open keeps it running
        # (5.5 s -> 10.8 s), so the screen survives a reconnect.
        self.ser = serial.Serial()
        self.ser.port, self.ser.baudrate, self.ser.timeout = port, baud, 0.1
        self.ser.dtr = False
        self.ser.rts = False
        self.ser.open()
        self.alive = True
        self.error = None
        self.thread = threading.Thread(target=self._read, daemon=True)
        self.thread.start()

    def _read(self):
        while self.alive and self.ser is not None:
            try:
                data = self.ser.read(512)
            except Exception as exc:  # unplugged cable
                self.error = str(exc)
                self.alive = False
                self.q.put(b"\n[port closed: " + str(exc).encode("utf-8", "replace") + b"]\n")
                break
            if data:
                self.rx += len(data)
                self.q.put(data)

    def write(self, data):
        if not self.ser or not self.alive:
            return False
        try:
            self.ser.write(data)
            self.ser.flush()
            self.tx += len(data)
            return True
        except Exception as exc:
            self.error = str(exc)
            self.alive = False
            return False

    def close(self):
        self.alive = False
        if self.thread and self.thread.is_alive():
            self.thread.join(timeout=0.5)
        self.thread = None
        if self.ser is not None:
            try:
                self.ser.dtr = False   # dropping the handle must not pulse the reset lines
                self.ser.rts = False
                self.ser.close()
            except Exception:
                pass
        self.ser = None


def make_app():
    import tkinter as tk
    from tkinter import filedialog, ttk

    accent = "#2C5BB4"
    bg = "#F5F7FA"

    class App(tk.Tk):
        def __init__(self, autoconnect=None):
            super().__init__()
            self.title("计算器串口助手")
            self.geometry("1040x680")
            self.configure(bg=bg)
            self.minsize(880, 560)

            self.link = Link()
            self.repl_mode = False   # device boots with the keys on the screen
            self.autoscroll = tk.BooleanVar(value=True)
            self.history = []
            self.hist_idx = -1

            style = ttk.Style(self)
            try:
                style.theme_use("clam")
            except tk.TclError:
                pass
            style.configure(".", background=bg, font=("Microsoft YaHei UI", 9))
            style.configure("Accent.TButton", background=accent, foreground="white",
                            font=("Microsoft YaHei UI", 9, "bold"))
            style.map("Accent.TButton", background=[("active", "#1E4A9A")])
            style.configure("Key.TButton", font=("Consolas", 10), padding=(2, 6))
            style.configure("TFrame", background=bg)
            style.configure("TLabel", background=bg)
            style.configure("TCheckbutton", background=bg)

            self._build()
            self._refresh_ports()
            if autoconnect:
                self.port_var.set(autoconnect)
                self.after(150, self._connect_or_disconnect)
            self.after(30, self._pump)
            self.protocol("WM_DELETE_WINDOW", self._on_close)
            self.bind("<F9>", lambda e: self._connect_or_disconnect())
            self.bind("<Control-Return>", lambda e: self._send_entry())
            self.bind_all("<Control-o>", lambda e: self._menu_key())

        # ---- layout ----
        def _build(self):
            top = ttk.Frame(self, padding=(10, 8, 10, 4))
            top.pack(side="top", fill="x")

            ttk.Label(top, text="串口").pack(side="left")
            self.port_var = tk.StringVar()
            self.port_box = ttk.Combobox(top, textvariable=self.port_var, width=10, state="readonly")
            self.port_box.pack(side="left", padx=(4, 4))
            ttk.Button(top, text="刷新", width=6, command=self._refresh_ports).pack(side="left")

            ttk.Label(top, text="波特率").pack(side="left", padx=(10, 0))
            self.baud_var = tk.StringVar(value="115200")
            ttk.Combobox(top, textvariable=self.baud_var, width=8, state="readonly",
                         values=("115200", "921600", "460800")).pack(side="left", padx=4)

            self.conn_btn = ttk.Button(top, text="连接", style="Accent.TButton", width=10,
                                       command=self._connect_or_disconnect)
            self.conn_btn.pack(side="left", padx=(6, 10))

            self.state_lbl = ttk.Label(top, text="未连接", foreground="#B91C1C")
            self.state_lbl.pack(side="left")

            ttk.Separator(top, orient="vertical").pack(side="left", fill="y", padx=10)
            ttk.Label(top, text="按键去向").pack(side="left")
            self.mode_lbl = ttk.Label(top, text="屏幕", foreground=accent,
                                      font=("Microsoft YaHei UI", 9, "bold"))
            self.mode_lbl.pack(side="left", padx=(4, 6))
            self.mode_btn = ttk.Button(top, text="切换 Ctrl-]", width=13, command=self._toggle_mode)
            self.mode_btn.pack(side="left")

            body = ttk.Frame(self, padding=(10, 0, 10, 0))
            body.pack(side="top", fill="both", expand=True)

            left = ttk.Frame(body)
            left.pack(side="left", fill="both", expand=True)
            self.log = tk.Text(left, wrap="none", bg="#FFFFFF", fg="#1E293B",
                               font=("Consolas", 10), insertbackground="#1E293B",
                               relief="flat", padx=8, pady=6)
            ys = ttk.Scrollbar(left, orient="vertical", command=self.log.yview)
            self.log.configure(yscrollcommand=ys.set)
            ys.pack(side="right", fill="y")
            self.log.pack(side="left", fill="both", expand=True)
            self.log.tag_configure("sys", foreground="#64748B")
            self.log.tag_configure("tx", foreground=accent)
            self.log.tag_configure("err", foreground="#B91C1C")
            self.log.configure(state="disabled")

            entry = ttk.Frame(body, padding=(8, 0, 0, 0))
            entry.pack(side="right", fill="y")
            grid = ttk.Frame(entry)
            grid.pack(side="top")
            for r, row in enumerate(KEYPAD):
                for c, (label, payload) in enumerate(row):
                    ttk.Button(grid, text=label, style="Key.TButton", width=7,
                               command=lambda p=payload: self._send_key(p)).grid(
                        row=r, column=c, padx=2, pady=2, sticky="nsew")
            apps = ttk.Frame(entry)
            apps.pack(side="top", fill="x", pady=(8, 0))
            for i, (label, which) in enumerate(APPS):
                ttk.Button(apps, text=label, width=6,
                           command=lambda w=which: self._send_app(w)).grid(
                    row=0, column=i, padx=2, pady=2, sticky="nsew")
            modes = ttk.Frame(entry)
            modes.pack(side="top", fill="x")
            for i, (label, payload) in enumerate(PLOT_KEYS):
                ttk.Button(modes, text=label, width=6, style="Key.TButton",
                           command=lambda p=payload: self._screen_key(p)).grid(
                    row=0, column=i, padx=2, pady=2, sticky="nsew")
            cmds = ttk.Frame(entry)
            cmds.pack(side="top", fill="x", pady=(10, 0))
            for i, (label, cmd) in enumerate(COMMANDS):
                ttk.Button(cmds, text=label, width=9,
                           command=lambda c=cmd: self._send_command(c)).grid(
                    row=i // 3, column=i % 3, padx=2, pady=2, sticky="nsew")

            bottom = ttk.Frame(self, padding=(10, 6, 10, 8))
            bottom.pack(side="bottom", fill="x")
            ttk.Label(bottom, text="发送").pack(side="left")
            self.entry = ttk.Entry(bottom, font=("Consolas", 11))
            self.entry.pack(side="left", fill="x", expand=True, padx=6)
            self.entry.bind("<Return>", lambda e: self._send_entry())
            self.entry.bind("<Up>", self._hist_prev)
            self.entry.bind("<Down>", self._hist_next)
            ttk.Button(bottom, text="发送", style="Accent.TButton", width=8,
                       command=self._send_entry).pack(side="left")
            ttk.Checkbutton(bottom, text="自动滚动", variable=self.autoscroll).pack(side="left", padx=10)
            ttk.Button(bottom, text="清屏", width=6, command=self._clear_log).pack(side="left")
            ttk.Button(bottom, text="保存日志", width=9, command=self._save_log).pack(side="left", padx=6)

            self.stats = ttk.Label(self, text="", foreground="#64748B", padding=(12, 0, 12, 6))
            self.stats.pack(side="bottom", fill="x")

        # ---- helpers ----
        def _write(self, data, note=None):
            if not self.link.write(data):
                self._log("[未连接]\n", "err")
                return False
            if note:
                self._log(note, "tx")
            return True

        def _log(self, text, tag=None):
            self.log.configure(state="normal")
            self.log.insert("end", text, tag or ())
            self.log.configure(state="disabled")
            if self.autoscroll.get():
                self.log.see("end")

        def _refresh_ports(self):
            ports = [p.device for p in list_ports.comports()]
            self.port_box["values"] = ports
            if ports and not self.port_var.get():
                preferred = [p for p in ports if p.upper() == "COM3"] or ports
                self.port_var.set(preferred[0])

        def _connect_or_disconnect(self):
            if self.link.alive:
                self.link.close()
                self.conn_btn.configure(text="连接")
                self.state_lbl.configure(text="未连接", foreground="#B91C1C")
                self._log("[已断开]\n", "sys")
                return
            port = self.port_var.get().strip()
            if not port:
                self._log("[没有可用串口]\n", "err")
                return
            try:
                self.link.open(port, int(self.baud_var.get()))
            except Exception as exc:
                self._log("[打开失败: %s]\n" % exc, "err")
                return
            self.conn_btn.configure(text="断开")
            self.state_lbl.configure(text="已连接 %s" % port, foreground="#15803D")
            self.repl_mode = False
            self._update_mode()
            self._log("[已连接 %s @ %s]\n" % (port, self.baud_var.get()), "sys")
            self.entry.focus_set()

        def _update_mode(self):
            if self.repl_mode:
                self.mode_lbl.configure(text="REPL", foreground="#B45309")
            else:
                self.mode_lbl.configure(text="屏幕", foreground=accent)

        def _toggle_mode(self):
            if self._write(KEY_REPL):
                self.repl_mode = not self.repl_mode
                self._update_mode()
                self._log("[按键 -> %s]\n" % ("REPL" if self.repl_mode else "屏幕"), "sys")

        def _send_key(self, payload):
            self._write(payload)
            self.entry.focus_set()

        def _menu_key(self):
            # Ctrl-O: the device takes the app menu in either mode, so no mode hop.
            self._write(KEY_APPS)
            self.entry.focus_set()
            return "break"

        def _screen_key(self, payload):
            # A screen key does nothing while the REPL owns the wire: hop over first.
            if self.repl_mode:
                if not self._write(KEY_REPL):
                    return
                self.repl_mode = False
                self._update_mode()
                time.sleep(0.05)
            self._send_key(payload)

        def _send_app(self, which):
            # ":app" only parses in the REPL; ask there and hand the keys back to the
            # screen, so the next button acts on the screen that just opened.
            if not self.repl_mode:
                if not self._write(KEY_REPL):
                    return
                self.repl_mode = True
                self._update_mode()
                time.sleep(0.05)
            if not self._write((":app " + which + "\r").encode("ascii"),
                               "[屏幕 -> %s]\n" % which):
                return
            time.sleep(0.08)
            if self._write(KEY_REPL):
                self.repl_mode = False
                self._update_mode()

        def _send_command(self, cmd):
            if not self.repl_mode:  # REPL commands only parse in REPL mode
                if not self._write(KEY_REPL):
                    return
                self.repl_mode = True
                self._update_mode()
                time.sleep(0.05)
            self._write((cmd + "\r").encode("ascii"), "[%s]\n" % cmd)

        def _send_entry(self):
            text = self.entry.get()
            if not text:
                return
            self.history.append(text)
            self.hist_idx = len(self.history)
            # The screen has no echo of its own, so show what was sent and where.
            echo = ("[REPL] " if self.repl_mode else "[屏幕] ") + text + "\n"
            if self._write((text + "\r").encode("utf-8"), echo):
                self.entry.delete(0, "end")

        def _hist_prev(self, _event):
            if not self.history:
                return
            self.hist_idx = max(0, self.hist_idx - 1)
            self.entry.delete(0, "end")
            self.entry.insert(0, self.history[self.hist_idx])

        def _hist_next(self, _event):
            if not self.history:
                return
            self.hist_idx = min(len(self.history), self.hist_idx + 1)
            self.entry.delete(0, "end")
            if self.hist_idx < len(self.history):
                self.entry.insert(0, self.history[self.hist_idx])

        def _clear_log(self):
            self.log.configure(state="normal")
            self.log.delete("1.0", "end")
            self.log.configure(state="disabled")

        def _save_log(self):
            path = filedialog.asksaveasfilename(defaultextension=".txt",
                                                filetypes=[("文本", "*.txt"), ("全部", "*.*")])
            if path:
                with open(path, "w", encoding="utf-8") as f:
                    f.write(self.log.get("1.0", "end"))

        # ---- the reader pump ----
        def _pump(self):
            chunks = []
            while True:
                try:
                    chunks.append(self.link.q.get_nowait())
                except queue.Empty:
                    break
            if chunks:
                raw = b"".join(chunks).decode("utf-8", "replace")
                raw = raw.replace(PROMPT_MARKER, "").replace("\r", "")
                self._log(raw)
            if not self.link.alive and self.conn_btn["text"] == "断开":
                self.conn_btn.configure(text="连接")
                self.state_lbl.configure(text="连接中断", foreground="#B91C1C")
            self.stats.configure(text="接收 %d B    发送 %d B    F9 连接/断开    Ctrl-O 应用菜单    Ctrl-Enter 发送"
                                      "    屏幕模式下按键无回显（结果仍会打印）"
                                      % (self.link.rx, self.link.tx))
            self.after(30, self._pump)

        def _on_close(self):
            self.link.close()
            self.destroy()

    return App


def selftest(port, baud=115200):
    """Headless: prove the wire works without a human watching the screen."""
    link = Link()
    link.open(port, baud)
    time.sleep(1.0)
    while not link.q.empty():
        link.q.get()
    link.write(b"7*6\r")
    time.sleep(1.2)
    out = b""
    while not link.q.empty():
        out += link.q.get()
    link.close()
    text = out.decode("utf-8", "replace")
    sys.stdout.buffer.write(out)
    ok = "42" in text
    print("\nselftest:", "ok" if ok else "FAILED (no 42 in the reply)")
    return 0 if ok else 1


def send_once(port, text, baud=115200):
    link = Link()
    link.open(port, baud)
    time.sleep(0.6)
    while not link.q.empty():
        link.q.get()
    link.write((text + "\r").encode("utf-8"))
    time.sleep(1.5)
    out = b""
    while not link.q.empty():
        out += link.q.get()
    link.close()
    sys.stdout.buffer.write(out)
    return 0


def main():
    ap = argparse.ArgumentParser(description="calculator serial helper")
    ap.add_argument("--selftest", metavar="PORT", help="send 7*6 headless and check for 42")
    ap.add_argument("--send", nargs=2, metavar=("PORT", "TEXT"), help="send one expression, print the reply")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--connect", metavar="PORT", help="connect to PORT as soon as the window opens")
    args = ap.parse_args()
    if args.selftest:
        return selftest(args.selftest, args.baud)
    if args.send:
        return send_once(args.send[0], args.send[1], args.baud)
    App = make_app()
    App(autoconnect=args.connect).mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
