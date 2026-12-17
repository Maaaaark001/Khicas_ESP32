#!/usr/bin/env python3
"""Grab the calculator screen over the serial line.

    py tools/fb_grab.py COM3 logs/screen.ppm
    py tools/fb_grab.py COM3 logs/home.ppm "\x0f"        # Ctrl-O -> HOME, then shoot
    py tools/fb_grab.py COM3 logs/r.ppm ":app plot" --repl # type in the REPL instead

The device answers ":fb" with a PPM (P6) image base64-encoded between "#FB" and
"#FB END" markers: 16 pixels per line, 64 characters per line, so the whole
240x320 frame is about 300 KB on the wire (~30 s at 115200 baud). Lines that are
not base64 (log output from the UI task) are dropped; a frame that still comes
out short is requested again.
"""
import base64
import re
import sys
import time

import serial

# --repl: the key script is REPL input (a control byte the REPL also honours, or a
# command) instead of a run of screen key presses.
repl_keys = "--repl" in sys.argv
if repl_keys:
    sys.argv.remove("--repl")

port = sys.argv[1] if len(sys.argv) > 1 else "COM3"
out = sys.argv[2] if len(sys.argv) > 2 else "logs/screen.ppm"
keys = sys.argv[3] if len(sys.argv) > 3 else ""


def grab(s):
    s.write(b":fb\n")
    buf = b""
    t0 = time.time()
    while time.time() - t0 < 120:
        d = s.read(8192)
        if d:
            buf += d
            if b"#FB END" in buf:
                break
    text = buf.decode("latin-1")
    i = text.find("#FB ")
    j = text.find("#FB END")
    if i < 0 or j < 0:
        return None, text[:300]
    head_end = text.find("\n", i)
    head = text[i:head_end].split()
    w, h = int(head[1]), int(head[2])
    body = text[head_end + 1:j]
    clean = [l.strip() for l in body.splitlines()
             if re.fullmatch(r"[A-Za-z0-9+/=]{40,}", l.strip())]
    data = base64.b64decode("".join(clean))
    return (w, h, data), None


def open_quiet(port, baud=115200):
    # Asserting DTR/RTS at open resets the chip: open with both lines low instead.
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, baud, 0.1
    s.dtr = False
    s.rts = False
    s.open()
    return s


def wait_quiet(s, quiet=0.7, maxw=5.0):
    t = time.time()
    last = time.time()
    while time.time() - t < maxw:
        if s.read(65536):
            last = time.time()
        elif time.time() - last > quiet:
            break
        time.sleep(0.05)


def ensure_mode(s, want_repl):
    # Ctrl-] prints "[keys -> REPL|screen]", so each toggle tells us where we landed
    # (nothing else is touched: no expression is typed and the tape is left alone).
    for _ in range(4):
        s.write(b"\x1d")
        time.sleep(0.25)
        if (b"-> REPL" in s.read(65536)) == want_repl:
            return True
    return False


s = open_quiet(port)
wait_quiet(s)
ensure_mode(s, True)
if keys:
    if not repl_keys:
        ensure_mode(s, False)  # hand the keys to the screen and play the script there
    # One byte at a time: the UI task drains the USB console in small reads while it
    # is also redrawing, so a whole script written in one go loses characters (the
    # screen ends up showing ")^10)" instead of the expression).
    payload = keys.encode().decode("unicode_escape").encode("latin-1")
    for b in payload:
        s.write(bytes([b]))
        s.flush()
        time.sleep(0.03)
    if repl_keys:
        s.write(b"\r")         # close the line so ":fb" is not glued onto it
    time.sleep(0.8)
    ensure_mode(s, True)
    s.read(65536)

frame = None
for attempt in range(3):
    frame, err = grab(s)
    if frame and len(frame[2]) == frame[0] * frame[1] * 3:
        break
    if frame:
        print("frame short: %d of %d bytes, retrying" % (len(frame[2]), frame[0] * frame[1] * 3))
    else:
        print("no frame: %s" % (err or "").replace("\n", " "))
    time.sleep(0.5)
# Hand the keys back to the screen, then drop the handle with the lines already low.
ensure_mode(s, False)
s.dtr = False
s.rts = False
time.sleep(0.1)
s.close()

if not frame:
    sys.exit("no frame after 3 tries")
w, h, data = frame
with open(out, "wb") as f:
    f.write(b"P6\n%d %d\n255\n" % (w, h))
    f.write(data)
print("wrote %s (%dx%d, %d bytes)" % (out, w, h, len(data)))
