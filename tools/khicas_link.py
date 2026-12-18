#!/usr/bin/env python3
"""Serial link to KhiCAS on the ESP32-S3 board.

Everything the PC helper and the verification suite need:
  * open/close the port without resetting the board (DTR/RTS low)
  * send text / special keys (the escape sequences ce_input.c understands)
  * read the serial result mirror (`#KRES\\t<expr>\\t<result>`)
  * grab a device-encoded PNG screenshot (`#KPNG` ... `#KPNGEND`)
  * toggle the Config-menu "2D history" switch to get linear keyboard input

Protocol summary (firmware/components/ce_port):
  Ctrl-]           -> screenshot dump
  0x1b [ A/B/C/D   -> arrows       0x1b O P/Q/R/S -> F1..F4
  0x1b [ 15~..24~  -> F5..F12      0x1b [ 2~/3~   -> INS/DEL
  0x1b [ 5~/6~     -> PgUp/PgDn
  0x1b [ a..j      -> 2nd alpha AC MENU SETUP VARS OPTN CATALOG STO UNDO
  ASCII printable  -> itself;  \\r = ENTER, 0x7f = DEL
Every evaluation also prints:  #KRES<TAB>expr<TAB>result

Idle wait: the device only answers requests, so drain() reads whatever is
pending for a short time.
"""
import base64
import io
import os
import struct
import time

from serial import Serial
from serial.tools import list_ports

BAUD = 115200

KEYS = {
    "enter": b"\r",
    "del": b"\x7f",
    "ins": b"\x1b[2~",
    "up": b"\x1b[A",
    "down": b"\x1b[B",
    "right": b"\x1b[C",
    "left": b"\x1b[D",
    "pgup": b"\x1b[5~",
    "pgdn": b"\x1b[6~",
    "f1": b"\x1bOP",
    "f2": b"\x1bOQ",
    "f3": b"\x1bOR",
    "f4": b"\x1bOS",
    "f5": b"\x1b[15~",
    "f6": b"\x1b[17~",
    "f7": b"\x1b[18~",
    "f8": b"\x1b[19~",
    "f9": b"\x1b[20~",
    "f10": b"\x1b[21~",
    "f11": b"\x1b[23~",
    "f12": b"\x1b[24~",
    "f13": b"\x1b[25~",
    "f14": b"\x1b[26~",
    "f15": b"\x1b[28~",
    "2nd": b"\x1b[a",
    "alpha": b"\x1b[b",
    "ac": b"\x1b[c",
    "menu": b"\x1b[d",
    "setup": b"\x1b[e",
    "vars": b"\x1b[f",
    "optn": b"\x1b[g",
    "catalog": b"\x1b[h",
    "sto": b"\x1b[i",
    "undo": b"\x1b[j",
    "quit": b"\x1b[k",
    "matrix": b"\x1b[l",
    "list": b"\x1b[m",
    "symb": b"\x1b[n",
    "stats": b"\x1b[o",
    "prgm": b"\x1b[p",
    "solve": b"\x1b[q",
    "apps": b"\x1b[r",
    "ans": b"\x1b[s",
    "esc": b"\x1b",
    "screenshot": b"\x1d",
    "exit": b"\x1b[0~",
}


def find_port(preferred=None):
    """Pick KHICAS_PORT, an explicit port, or the first USB-serial ESP32 port."""
    cand = preferred or os.environ.get("KHICAS_PORT")
    ports = list(list_ports.comports())
    if cand:
        return cand
    # Prefer the native USB-Serial-JTAG (VID 303A) or a USB-UART bridge.
    for p in ports:
        desc = (p.description or "").lower()
        if "303a" in (p.hwid or "").lower() or "usb" in desc or "esp32" in desc:
            return p.device
    if ports:
        return ports[0].device
    return "COM3"


class KhiCasLink:
    def __init__(self, port=None, baud=BAUD, timeout=0.1, text_delay=0.05):
        self.port = find_port(port)
        self.baud = baud
        self.timeout = timeout
        self.text_delay = text_delay
        self.ser = None
        self._rx = b""

    # ---------------------------------------------------------------- port --
    def open(self):
        s = Serial()
        s.port = self.port
        s.baudrate = self.baud
        s.timeout = self.timeout
        # Holding both lines low before open avoids the USB-Serial-JTAG reset.
        s.dtr = False
        s.rts = False
        s.open()
        self.ser = s
        return self

    def close(self):
        if self.ser is not None:
            try:
                self.ser.dtr = False
                self.ser.rts = False
                self.ser.close()
            except Exception:
                pass
            self.ser = None

    def __enter__(self):
        return self.open()

    def __exit__(self, *exc):
        self.close()

    # ------------------------------------------------------------- raw I/O --
    def write(self, data):
        if isinstance(data, str):
            data = data.encode()
        self.ser.write(data)

    def send_text(self, text, delay=None):
        d = self.text_delay if delay is None else delay
        for ch in text.encode():
            self.ser.write(bytes([ch]))
            time.sleep(d)

    def send_key(self, name, delay=0.03):
        self.write(KEYS[name])
        time.sleep(delay)

    def drain(self, secs=0.15):
        t0 = time.time()
        out = b""
        while time.time() - t0 < secs:
            c = self.ser.read(8192)
            if c:
                out += c
        return out

    # ------------------------------------------------------------ protocol --
    def reset(self, wait=3.0):
        """Hard-reset the board through the USB-Serial-JTAG peripheral.

        The Windows usbser.sys driver only forwards SET_CONTROL_LINE_STATE
        when RTS changes, and the USB-Serial-JTAG bridge needs the trailing
        DTR write that esptool uses for its hard-reset sequence.  A bare
        RTS pulse works only intermittently (observed 1/4 on this board).
        """
        self.ser.setDTR(False)
        self.ser.setRTS(False)
        self.ser.setDTR(False)
        time.sleep(0.2)
        self.ser.setRTS(True)
        self.ser.setDTR(False)
        time.sleep(0.2)
        self.drain(0.2)
        time.sleep(wait)
        self.sync_time()
        return self.drain(0.2)

    def read_until(self, markers, timeout=10.0):
        """Read raw bytes until one of markers appears or timeout."""
        if isinstance(markers, (bytes, bytearray)):
            markers = [bytes(markers)]
        markers = [bytes(m) for m in markers]
        t0 = time.time()
        buf = b""
        while time.time() - t0 < timeout:
            c = self.ser.read(4096)
            if not c:
                continue
            buf += c
            for m in markers:
                if m in buf:
                    return buf, m, time.time() - t0
        return buf, None, time.time() - t0

    def dismiss_splash(self, wait=1.5):
        """Press a key to leave the splash screen / land on the CAS prompt."""
        self.drain(0.1)
        self.write(b"\r")
        time.sleep(wait)
        self.drain(0.2)

    def sync_time(self, epoch=None):
        """Set the calculator wall clock from the host (or an explicit epoch).

        The firmware's ce_input control byte 0x1f consumes the next 8 bytes as
        a little-endian uint64 Unix timestamp and stores it in NVS. Nothing is
        echoed and the bytes never enter the key queue.
        """
        if epoch is None:
            epoch = int(time.time())
        self.write(b"\x1f" + struct.pack("<Q", int(epoch)))
        time.sleep(0.12)

    def set_linear_mode(self, linear=True):
        """Force 1-D linear input (linear=True) or 2-D history (False).

        Uses a serial control byte understood by ce_input.c: 0x1c = linear,
        0x1e = 2D history.  Unlike the Config menu it is idempotent, so the
        host can always send it on connect without knowing the current state.
        """
        self.write(b"\x1c" if linear else b"\x1e")
        time.sleep(0.1)
        self.drain(0.05)

    def eval(self, expr, timeout=30.0, double_enter=True, retries=1):
        """Type an expression and return dict(result, expr, elapsed).

        With 2D history off, Enter evaluates immediately.  Timing starts at the
        Enter and the port is polled at 10 ms so the measurement is not
        quantised to the 100 ms port timeout.

        Two Enter quirks of the shell are handled when double_enter is true:
          * if the device is still in its default 2D mode the first Enter only
            confirms the 2D editor, so a fallback Enter is sent 0.35 s later
            when no result has come back yet;
          * after a result that the shell drew in 2D (symbolic results) the
            next single Enter is swallowed, so one settle Enter is sent after
            each result to return the line to a clean prompt.
        """
        self.drain(0.08)
        self.send_text(expr)
        t0 = time.time()
        self.write(b"\r")
        buf = self._rx
        self._rx = b""
        result = None
        next_fallback = 0.4
        old_timeout = self.ser.timeout
        self.ser.timeout = 0.01
        while time.time() - t0 < timeout:
            c = self.ser.read(4096)
            if c:
                buf += c
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    line = line.replace(b"\r", b"")
                    if line.startswith(b"#KRES\t"):
                        parts = line.split(b"\t", 2)
                        if len(parts) == 3:
                            result = {
                                "expr": parts[1].decode("utf-8", "replace"),
                                "result": parts[2].decode("utf-8", "replace").strip(),
                                "elapsed": time.time() - t0,
                            }
                if result is not None:
                    break
            if double_enter and time.time() - t0 >= next_fallback:
                # 2D 模式/编辑器状态可能吞掉回车：每隔 0.4 s 补发一次（最多 4 次）
                self.write(b"\r")
                next_fallback += 0.4
                if next_fallback > 2.0:
                    next_fallback = 1e9
        self._rx = buf
        self.ser.timeout = old_timeout
        if result is not None:
            if double_enter:
                self.write(b"\r")          # settle the edit line
                time.sleep(0.04)
                self.ser.timeout = 0.01
                self._rx += self.ser.read(4096)
                self.ser.timeout = old_timeout
            return result
        return {"expr": expr, "result": None, "elapsed": time.time() - t0,
                "raw": buf[-400:].decode("utf-8", "replace")}

    def screenshot(self, timeout=8.0, attempts=3):
        """Trigger Ctrl-] and decode the device PNG.

        The USB console can drop a byte under load, so validate the base64
        length / decoded PNG length and retry when a frame is truncated.
        Returns (pil_image_or_None, info_dict).
        """
        last_info = {}
        for attempt in range(attempts):
            im, info = self._screenshot_once(timeout)
            last_info = info
            if im is not None:
                info["attempts"] = attempt + 1
                return im, info
            time.sleep(0.08)
            self.drain(0.08)
        return None, last_info

    def _screenshot_once(self, timeout=8.0):
        self.drain(0.05)
        self.write(b"\x1d")
        t0 = time.time()
        buf = b""
        lines = []
        header = None
        done = False
        while time.time() - t0 < timeout:
            c = self.ser.read(4096)
            if not c:
                continue
            buf += c
            text = buf.replace(b"\r", b"").decode("utf-8", "replace")
            lines = text.split("\n")
            # #KPNGEND may itself be missing if the last byte was dropped;
            # stop once the expected number of base64 lines has arrived.
            for i, ln in enumerate(lines):
                if ln.startswith("#KPNG "):
                    p = ln.split()
                    if len(p) >= 4:
                        header = (i, int(p[1]), int(p[2]), int(p[3]))
                        need_chars = 4 * ((header[3] + 2) // 3)
                        need_lines = (need_chars + 63) // 64
                        got = 0
                        for x in lines[i + 1:]:
                            s = x.strip()
                            if s == "#KPNGEND":
                                done = True
                                break
                            if s.startswith("#"):
                                continue
                            got += 1
                            if got >= need_lines and lines[-1] == "":
                                done = True
                                break
                    break
                if ln.startswith("#KPNGERR") or ln.startswith("#FB "):
                    done = True
                    break
            if done:
                break
        elapsed = time.time() - t0
        text = buf.replace(b"\r", b"").decode("utf-8", "replace")
        lines = text.split("\n")
        info = {"seconds": elapsed, "bytes": len(buf), "error": None,
                "width": 0, "height": 0, "png_bytes": 0}
        start = None
        end_tok = "#FBEND"
        for i, ln in enumerate(lines):
            if ln.startswith("#KPNG "):
                p = ln.split()
                info["width"], info["height"] = int(p[1]), int(p[2])
                info["png_bytes"] = int(p[3])
                start = i + 1
                end_tok = "#KPNGEND"
                break
            if ln.startswith("#FB "):
                p = ln.split()
                info["width"], info["height"] = int(p[1]), int(p[2])
                start = i + 1
                break
            if ln.startswith("#KPNGERR"):
                info["error"] = ln
                return None, info
        if start is None:
            info["error"] = "no screenshot header: %r" % text[-200:]
            return None, info
        end = len(lines)
        for j in range(start, len(lines)):
            if lines[j].strip() == end_tok:
                end = j
                break
        b64_lines = [x.strip() for x in lines[start:end]
                     if x.strip() and not x.strip().startswith("#")]
        if end_tok == "#KPNGEND":
            need_chars = 4 * ((info["png_bytes"] + 2) // 3)
            for idx, s in enumerate(b64_lines):
                if len(s) > 64 or (idx < len(b64_lines) - 1 and len(s) != 64):
                    info["error"] = "bad base64 line %d len %d" % (idx, len(s))
                    return None, info
            b64 = "".join(b64_lines)
            if len(b64) < need_chars:
                info["error"] = "short base64 %d < %d" % (len(b64), need_chars)
                return None, info
            b64 = b64[:need_chars]
            try:
                data = base64.b64decode(b64, validate=True)
            except Exception as e:
                info["error"] = "base64: %s" % e
                return None, info
            if len(data) != info["png_bytes"]:
                info["error"] = "png length %d != %d" % (len(data), info["png_bytes"])
                return None, info
            try:
                from PIL import Image
                im = Image.open(io.BytesIO(data)).convert("RGB")
                im.load()
                info["b64_bytes"] = len(buf)
                return im, info
            except Exception as e:
                info["error"] = "decode: %s" % e
                return None, info
        b64 = "".join(b64_lines)
        try:
            data = base64.b64decode(b64)
            from PIL import Image
            raw = data[: info["width"] * info["height"] * 3]
            im = Image.frombytes("RGB", (info["width"], info["height"]), raw)
            info["b64_bytes"] = len(buf)
            return im, info
        except Exception as e:
            info["error"] = "decode: %s" % e
            return None, info

    def save_screenshot(self, path):
        im, info = self.screenshot()
        if im is not None:
            im.save(path)
        return im, info
