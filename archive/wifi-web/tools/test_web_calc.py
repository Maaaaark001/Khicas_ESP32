#!/usr/bin/env python3
"""Functional test for the KhiCAS CE web calculator (HTTP + WebSocket).

Usage:
    python tools/test_web_calc.py [--host 192.168.4.1] [--port 80] [--ws-port 81]

Connects to the calculator's SoftAP/STA address and exercises:
  * gzipped index page
  * /api/status, /api/settings, /api/time, /api/wifi
  * /api/files upload -> list -> download -> delete
  * ws://host:81/ws handshake, ping/pong, full binary screen frame (CES1)
  * HTTP API remains responsive while the WebSocket is connected
Exit code 0 only if every check passes.  No third-party packages needed.
"""
import argparse
import base64
import gzip
import hashlib
import json
import os
import socket
import struct
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

RESULTS = []


def record(name, ok, detail=""):
    RESULTS.append((name, bool(ok), detail))
    print("[%s] %-34s %s" % ("PASS" if ok else "FAIL", name, detail))


class Http:
    def __init__(self, host, port):
        self.host = host
        self.port = port
        self.base = "http://%s:%d" % (host, port)

    def request(self, method, path, data=None, headers=None, timeout=10):
        req = urllib.request.Request(self.base + path, data=data, method=method)
        req.add_header("Cache-Control", "no-cache")
        for k, v in (headers or {}).items():
            req.add_header(k, v)
        try:
            with urllib.request.urlopen(req, timeout=timeout) as r:
                return r.status, dict(r.headers), r.read()
        except urllib.error.HTTPError as e:
            return e.code, dict(e.headers or {}), e.read()


class Ws:
    def __init__(self, host, port, path="/ws", timeout=4.0):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.settimeout(timeout)
        self.buf = b""
        key = base64.b64encode(os.urandom(16)).decode()
        req = (
            "GET %s HTTP/1.1\r\nHost: %s:%d\r\nUpgrade: websocket\r\n"
            "Connection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n" % (path, host, port, key)
        )
        self.sock.sendall(req.encode())
        while b"\r\n\r\n" not in self.buf:
            c = self.sock.recv(4096)
            if not c:
                raise RuntimeError("WS handshake closed")
            self.buf += c
        head, self.buf = self.buf.split(b"\r\n\r\n", 1)
        if b" 101 " not in head.split(b"\r\n")[0]:
            raise RuntimeError("WS handshake failed: %r" % head[:120])
        want = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest())
        if want not in head:
            raise RuntimeError("bad Sec-WebSocket-Accept")

    def send(self, opcode, payload=b""):
        mask = os.urandom(4)
        n = len(payload)
        hdr = bytes([0x80 | opcode])
        if n < 126:
            hdr += bytes([0x80 | n])
        elif n < 65536:
            hdr += bytes([0x80 | 126]) + struct.pack("!H", n)
        else:
            hdr += bytes([0x80 | 127]) + struct.pack("!Q", n)
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        self.sock.sendall(hdr + mask + masked)

    def _read(self, n):
        while len(self.buf) < n:
            c = self.sock.recv(65536)
            if not c:
                raise RuntimeError("WS closed")
            self.buf += c
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def recv(self):
        b0, b1 = self._read(2)
        opcode = b0 & 0x0F
        masked = b1 & 0x80
        n = b1 & 0x7F
        if n == 126:
            n = struct.unpack("!H", self._read(2))[0]
        elif n == 127:
            n = struct.unpack("!Q", self._read(8))[0]
        mask = self._read(4) if masked else None
        payload = self._read(n)
        if mask:
            payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        return opcode, payload

    def close(self):
        try:
            self.send(8, b"")
        except Exception:
            pass
        try:
            self.sock.close()
        except Exception:
            pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="192.168.4.1")
    ap.add_argument("--port", type=int, default=80)
    ap.add_argument("--ws-port", type=int, default=81)
    args = ap.parse_args()
    h = Http(args.host, args.port)

    try:
        st, hdr, body = h.request("GET", "/")
        hdr_l = {str(k).lower(): str(v) for k, v in hdr.items()}
        ok = st == 200 and "gzip" in hdr_l.get("content-encoding", "").lower()
    except Exception as e:
        print("Cannot reach web calculator at %s:%d: %s" % (args.host, args.port, e))
        return 2
    try:
        html = gzip.decompress(body).decode("utf-8", "replace") if "gzip" in str(hdr).lower() else body.decode("utf-8", "replace")
    except Exception as e:
        html = ""
        print("gzip decode:", e)
    record("index gzip", st == 200 and "KhiCAS" in html and "id=\"lcd\"" in html,
           "HTTP %d, html %d bytes" % (st, len(html)))

    try:
        st, _, body = h.request("GET", "/api/status")
        s = json.loads(body)
        ok = st == 200 and s.get("fw") and "mode" in s and "time" in s and "storage_total" in s
        record("GET /api/status", ok, "fw=%s mode=%s ip=%s time=%s" % (s.get("fw"), s.get("mode"), s.get("ip"), s.get("time")))
    except Exception as e:
        record("GET /api/status", False, str(e))

    # settings round-trip, restoring the original values
    try:
        st, _, body = h.request("GET", "/api/settings")
        orig = json.loads(body)
        payload = {"theme": 2, "sleep": 60, "overlay": True}
        st, _, body = h.request("POST", "/api/settings", json.dumps(payload).encode(), {"Content-Type": "application/json"})
        got = json.loads(body)
        ok = got.get("ok") and got.get("theme") == 2 and got.get("sleep") == 60
        record("POST /api/settings", ok, "theme=%s sleep=%s" % (got.get("theme"), got.get("sleep")))
        restore = {k: orig.get(k) for k in ("theme", "sleep", "overlay") if k in orig}
        h.request("POST", "/api/settings", json.dumps(restore).encode(), {"Content-Type": "application/json"})
    except Exception as e:
        record("POST /api/settings", False, str(e))

    try:
        epoch = int(time.time())
        st, _, body = h.request("POST", "/api/time", json.dumps({"epoch": epoch}).encode(), {"Content-Type": "application/json"})
        got = json.loads(body)
        st2, _, body2 = h.request("GET", "/api/time")
        now = json.loads(body2)
        ok = got.get("ok") and abs(now.get("epoch", 0) - epoch) <= 3 and now.get("valid") is True
        record("time sync API", ok, "set=%d device=%s valid=%s" % (epoch, now.get("epoch"), now.get("valid")))
    except Exception as e:
        record("time sync API", False, str(e))

    try:
        st, _, body = h.request("GET", "/api/wifi")
        w = json.loads(body)
        ok = "mode" in w and "ap_ssid" in w and "sta_ssid" in w
        record("GET /api/wifi", ok, "mode=%s ap=%s sta=%s" % (w.get("mode"), w.get("ap_ssid"), w.get("sta_ssid")))
    except Exception as e:
        record("GET /api/wifi", False, str(e))

    fname = "webtest_%d.py" % (os.getpid())
    content = b"print('hello from web upload', 2+2)\n"
    try:
        q = urllib.parse.urlencode({"name": fname})
        st, _, body = h.request("POST", "/api/files?" + q, content, {"Content-Type": "application/octet-stream"})
        up = json.loads(body)
        st_list, _, blist = h.request("GET", "/api/files")
        names = [f["name"] for f in json.loads(blist).get("files", [])]
        st_get, _, got = h.request("GET", "/api/file?" + q)
        ok = up.get("ok") and fname in names and st_get == 200 and got == content
        record("file upload/list/download", ok, "name=%s size=%s" % (fname, len(got)))
        st_del, _, bdel = h.request("DELETE", "/api/files?" + q)
        st_list2, _, blist2 = h.request("GET", "/api/files")
        names2 = [f["name"] for f in json.loads(blist2).get("files", [])]
        record("file delete", json.loads(bdel).get("ok") and fname not in names2, "HTTP %d" % st_del)
    except Exception as e:
        record("file upload/list/download", False, str(e))

    ws = None
    try:
        ws = Ws(args.host, args.ws_port)
        ws.send(1, json.dumps({"t": "ping", "id": 42}).encode())
        got_pong = False
        full = None
        t0 = time.time()
        while time.time() - t0 < 5:
            op, payload = ws.recv()
            if op == 1:
                try:
                    m = json.loads(payload)
                    if m.get("t") == "pong" and m.get("id") == 42:
                        got_pong = True
                except Exception:
                    pass
            elif op == 2:
                if len(payload) >= 12 and payload[:4] == b"CES1":
                    if payload[7] & 1:
                        full = payload
                    if got_pong:
                        break
            elif op == 8:
                break
        record("WS ping/pong", got_pong, "id=42")
        if full:
            rows, nbands, flags, pal = full[5], full[6], full[7], struct.unpack_from("<H", full, 8)[0]
            exp = 12 + 128 * 3 + nbands * (1 + 16 * 320)
            ok = rows == 16 and nbands == 15 and (flags & 1) and pal == 128 and len(full) == exp
            record("WS full screen frame", ok, "bytes=%d bands=%d pal=%d" % (len(full), nbands, pal))
        else:
            record("WS full screen frame", False, "no full CES1 frame within 5s")
        # A partial 'full' request should also produce a full frame.
        ws.send(1, json.dumps({"t": "full"}).encode())
        t0 = time.time()
        full2 = None
        while time.time() - t0 < 5:
            op, payload = ws.recv()
            if op == 2 and len(payload) >= 12 and payload[:4] == b"CES1" and (payload[7] & 1):
                full2 = payload
                break
        record("WS full refresh request", full2 is not None, "%d bytes" % (len(full2) if full2 else 0))
        st, _, body = h.request("GET", "/api/status", timeout=3)
        record("HTTP while WS connected", st == 200 and json.loads(body).get("fw") is not None, "HTTP %d" % st)
    except Exception as e:
        record("WebSocket", False, str(e))
    finally:
        if ws:
            ws.close()

    passed = sum(1 for _, ok, _ in RESULTS if ok)
    total = len(RESULTS)
    print("\n%d/%d passed" % (passed, total))
    return 0 if passed == total else 1


if __name__ == "__main__":
    sys.exit(main())
