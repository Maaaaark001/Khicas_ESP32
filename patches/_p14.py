#!/usr/bin/env python3
"""Patch ti-ce-main/src/k_csdk.h for the ESP32 port.

k_csdk.h:50 defines kb_Data as a pointer to the CE keypad matrix at 0xF50010.
That address does not exist on an ESP32-S3: k_csdk.c:268 and :347 dereference
it, which is a LoadProhibited panic. Point it at an ordinary array the port can
fill (ce_input.c keeps it in sync with the scan-code queue).

Idempotent.
"""
import pathlib
import sys

SRC = pathlib.Path("ti-ce-main/src/k_csdk.h")
OLD = "  #define kb_Data (uint8_t)((volatile uint16_t*)0xF50010)"
NEW = """#ifdef ESP32_PORT
  /* No CE keypad matrix here; ce_input.c keeps this array current. */
  extern uint8_t kb_Data[7];
#else
  #define kb_Data (uint8_t)((volatile uint16_t*)0xF50010)
#endif"""


def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    if "extern uint8_t kb_Data[7];" in text:
        print("k_csdk.h: already patched")
        return 0
    if OLD not in text:
        print("k_csdk.h: pattern not found", file=sys.stderr)
        return 1
    SRC.write_text(text.replace(OLD, NEW, 1), encoding="utf-8", errors="surrogateescape")
    print("k_csdk.h: patched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
