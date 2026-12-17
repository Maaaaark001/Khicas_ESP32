#!/usr/bin/env python3
"""Drop the redundant full-screen flush in getkey() (performance).

On the CE, sync_screen() is a no-op (the LCD controller scans lcd_Ram by
itself).  On the ESP32 port _p16.py turned it into ce_screen_flush(), one
full-screen SPI blit (~42 ms).  getkey() already syncs on entry and the screen
does not change while it waits for a key (only display_time() rewrites the
clock text once a minute, and the next redraw flushes that too).  Calling
sync_screen() again when a serial key arrives therefore cost a second full
frame on every keystroke.

Idempotent.
"""
import pathlib
import sys

SRC = pathlib.Path("ti-ce-main/src/k_csdk.c")

OLD = """      { int pk=ce_input_key(); if (pk) { sync_screen(); return pk; } }"""

NEW = """      /* No sync_screen() here: on this port it is a full-screen SPI flush
       * (~42 ms); getkey() already synced on entry, and the screen only waits
       * for the key while the clock text is refreshed once a minute (flushed
       * by the next redraw). _p22.py */
      { int pk=ce_input_key(); if (pk) return pk; }"""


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
