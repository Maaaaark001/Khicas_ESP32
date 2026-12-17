#!/usr/bin/env python3
r"""Serial harness for the ESP32-S3 CAS REPL.

The firmware prints "\x1e> " at every prompt; "\x1e" (record separator) is the
end-of-command marker, so the host never has to guess from rendered text.

  read    python tools/serial_repl.py --read 3
  one     python tools/serial_repl.py --send "2+2" --read 5
  script  python tools/serial_repl.py --script file.txt --settle 1.5

--send escapes \r \n \t \xNN. In script mode each line waits for the marker before
the next one goes out (the device queue has depth one and rejects a busy submit).
"""
import argparse
import re
import sys
import time

import serial

# fmt.c renders 2D math with box-drawing characters; a GBK console cannot encode
# them, so force UTF-8 on the way out.
try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

MARKER = b"\x1e"
STATUS_RE = re.compile(r"\[(ok|error|cancelled|timeout), (\d+) ms")


def unescape(s: str) -> bytes:
    out = bytearray()
    i = 0
    while i < len(s):
        ch = s[i]
        if ch == "\\" and i + 1 < len(s):
            n = s[i + 1]
            simple = {"r": b"\r", "n": b"\n", "t": b"\t", "0": b"\x00", "\\": b"\\"}
            if n in simple:
                out += simple[n]
                i += 2
                continue
            if n == "x":
                out += bytes([int(s[i + 2:i + 4], 16)])
                i += 4
                continue
        out += ch.encode()
        i += 1
    return bytes(out)


class Port:
    def __init__(self, name: str, baud: int) -> None:
        self.ser = serial.Serial()
        self.ser.port = name
        self.ser.baudrate = baud
        self.ser.timeout = 0.05
        self.ser.write_timeout = 2.0
        self.ser.dtr = False
        self.ser.rts = False

    def open(self) -> None:
        self.ser.open()
        self.ser.dtr = False
        self.ser.rts = False

    def read_for(self, seconds: float) -> str:
        end = time.time() + seconds
        text = ""
        while time.time() < end:
            data = self.ser.read(4096)
            if data:
                chunk = data.decode("utf-8", "replace").replace("\x1e", "")
                text += chunk
                sys.stdout.write(chunk)
                sys.stdout.flush()
        return text

    def read_until_marker(self, timeout: float) -> bytes:
        """Reads until the prompt marker, echoing decoded text (marker stripped)."""
        end = time.time() + timeout
        buf = b""
        while time.time() < end:
            data = self.ser.read(4096)
            if not data:
                continue
            buf += data
            if MARKER in buf:
                head, _, tail = buf.partition(MARKER)
                sys.stdout.write(head.decode("utf-8", "replace"))
                sys.stdout.flush()
                # Anything after the marker is the next prompt's text; keep it for
                # the next call so nothing is lost.
                self.pending = tail
                return head
            sys.stdout.write(data.decode("utf-8", "replace"))
            sys.stdout.flush()
        return buf

    def write(self, data: bytes) -> None:
        self.ser.write(data)
        self.ser.flush()

    def close(self) -> None:
        self.ser.close()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM3")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--read", type=float, default=3.0, help="seconds to keep reading")
    ap.add_argument("--settle", type=float, default=0.0, help="seconds to read before sending")
    ap.add_argument("--send", default=None)
    ap.add_argument("--script", default=None, help="file with one expression per line")
    ap.add_argument("--timeout", type=float, default=120.0, help="per-expression timeout in script mode")
    ap.add_argument("--cancel-after", type=float, default=0.0,
                    help="script mode: send Ctrl-C this many seconds after each line")
    args = ap.parse_args()

    port = Port(args.port, args.baud)
    port.open()

    if args.script:
        with open(args.script, "r", encoding="utf-8") as f:
            lines = [ln.rstrip("\r\n") for ln in f]
            lines = [ln.strip() for ln in lines if ln.strip() and not ln.strip().startswith("#")]
        total_t0 = time.time()
        port.read_for(0.3)
        if args.settle:
            port.read_for(args.settle)

        ok = err = cancelled = timeout = 0
        engine_ms = 0
        slowest = ("", 0)
        for i, expr in enumerate(lines, 1):
            port.write(unescape(expr) + b"\n")
            if args.cancel_after:
                time.sleep(args.cancel_after)
                port.write(b"\x03")
            text = port.read_until_marker(args.timeout)
            body = text.decode("utf-8", "replace")
            m = STATUS_RE.search(body)
            if m:
                kind, ms = m.group(1), int(m.group(2))
                engine_ms += ms
                if ms > slowest[1]:
                    slowest = (expr[:40], ms)
                if kind == "ok":
                    ok += 1
                elif kind == "cancelled":
                    cancelled += 1
                elif kind == "timeout":
                    timeout += 1
                else:
                    err += 1
            if "Stop:" in body:
                err += 1
            if i % 200 == 0:
                print("\n[harness] %d/%d lines, %.0fs" % (i, len(lines), time.time() - total_t0))
        print("\n[harness] %d lines: ok=%d error=%d cancelled=%d timeout=%d, engine total %.2fs, slowest %r %d ms, wall %.1fs"
              % (len(lines), ok, err, cancelled, timeout, engine_ms / 1000.0,
                 slowest[0], slowest[1], time.time() - total_t0))
        port.close()
        return 0 if err == 0 else 1

    port.read_for(0.15)
    if args.settle:
        port.read_for(args.settle)
    if args.send is not None:
        port.write(unescape(args.send))
    port.read_for(args.read)
    port.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
