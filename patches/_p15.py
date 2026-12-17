#!/usr/bin/env python3
"""Patch ti-ce-main/src/k_csdk.c so getkey() reads this port's key queue.

getkey() translates CE scan codes into KhiCAS KEY_* codes through a 100 line
switch. Rather than reproduce that table, the port hands over the KEY_* codes
directly (ce_input_key(), which ce_input.c fills from the serial line).

The check has to sit INSIDE the inner poll loop, not just at the top of the
outer one: that inner loop spins for joff iterations (10 000 x 10 ms = 100 s)
before returning to the outer loop, so a key that arrives meanwhile would sit
in the queue for up to a minute and a half. The splash screen waits in exactly
that loop, which is why the first keypress appeared to do nothing.

Idempotent.
"""
import pathlib
import sys

SRC = pathlib.Path("ti-ce-main/src/k_csdk.c")

OUTER = """int getkey(int allow_suspend){
  sync_screen();
  display_time();//statusline(0);
  for (;;){"""

OUTER_NEW = """#ifdef ESP32_PORT
/* ce_input.c: the next KhiCAS key code from the serial line, 0 when idle. */
extern int ce_input_key(void);
#endif

int getkey(int allow_suspend){
  sync_screen();
  display_time();//statusline(0);
  for (;;){"""

INNER = """      if (j<joff){
        if ((j&0x3ff)==0x3ff)
          display_time();
        i=os_GetCSC();
      }"""

INNER_NEW = """#ifdef ESP32_PORT
      /* Keys from the serial line arrive already translated, so they skip the
       * scan-code switch below. This check must be inside the loop: it spins
       * for joff iterations before the outer loop gets another turn. */
      { int pk=ce_input_key(); if (pk) { sync_screen(); return pk; } }
#endif
      if (j<joff){
        if ((j&0x3ff)==0x3ff)
          display_time();
        i=os_GetCSC();
      }"""


def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    changed = False

    if "ce_input_key" not in text:
        if OUTER not in text:
            print("k_csdk.c: getkey header not found", file=sys.stderr)
            return 1
        text = text.replace(OUTER, OUTER_NEW, 1)
        changed = True

    if INNER in text and "int pk=ce_input_key(); if (pk) { sync_screen(); return pk; }\n#endif\n      if (j<joff)" not in text:
        text = text.replace(INNER, INNER_NEW, 1)
        changed = True

    if changed:
        SRC.write_text(text, encoding="utf-8", errors="surrogateescape")
        print("k_csdk.c: getkey patched")
    else:
        print("k_csdk.c: getkey already patched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())