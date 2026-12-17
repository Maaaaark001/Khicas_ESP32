#!/usr/bin/env python3
"""Patch ti-ce-main/src/k_csdk.c for the ESP32 port.

The CE keypad "on" latch and the kb_Data matrix are memory-mapped registers at
0xF00020 / 0xF50010. Those addresses do not exist on an ESP32-S3: reading them
raises a LoadProhibited panic, which is exactly what killed the first :khicas
start (getkey -> kb_On). Route them through the port instead.

Idempotent: re-running changes nothing.
"""
import pathlib
import sys

SRC = pathlib.Path("ti-ce-main/src/k_csdk.c")

OLD = """#define kb_On (*(volatile uint8_t*)0xF00020 & 1)
#define kb_EnableOnLatch() ((*(volatile uint8_t*)0xF0002C) |= 1)
#define kb_DisableOnLatch() ((*(volatile uint8_t*)0xF0002C) &= ~1)
#define kb_ClearOnLatch() ((*(volatile uint8_t*)0xF00028) = 1)
"""

NEW = """#ifdef ESP32_PORT
/* There is no CE keypad controller here, so the "on" latch never asserts and
 * the matrix is ordinary memory the port fills. */
#define kb_On 0
#define kb_EnableOnLatch() ((void)0)
#define kb_DisableOnLatch() ((void)0)
#define kb_ClearOnLatch() ((void)0)
#else
#define kb_On (*(volatile uint8_t*)0xF00020 & 1)
#define kb_EnableOnLatch() ((*(volatile uint8_t*)0xF0002C) |= 1)
#define kb_DisableOnLatch() ((*(volatile uint8_t*)0xF0002C) &= ~1)
#define kb_ClearOnLatch() ((*(volatile uint8_t*)0xF00028) = 1)
#endif
"""


def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    if NEW in text:
        print("k_csdk.c: already patched")
        return 0
    if OLD not in text:
        print("k_csdk.c: pattern not found", file=sys.stderr)
        return 1
    SRC.write_text(text.replace(OLD, NEW, 1), encoding="utf-8", errors="surrogateescape")
    print("k_csdk.c: patched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
