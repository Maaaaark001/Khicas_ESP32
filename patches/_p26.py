#!/usr/bin/env python3
"""Skip KhiCAS's blocking "Press any key" intro screen on ESP32.

restore_session() draws the KhiCAS welcome text and then waits in ck_getkey() for
any key.  On this board the launcher's Enter (after the ce_ui splash) is what
enters KhiCAS, so that extra key wait leaves the device stuck on the intro until
a second key arrives and breaks every automated test that sends one Enter.
Load the session and return immediately; Console_Disp() draws the prompt on the
next line.  Idempotent.
"""
import pathlib
import sys

SRC = pathlib.Path("ti-ce-main/src/main.cc")

OLD = '''  if (load_console_state_smem((filename+".xw").c_str())){
    int key; ck_getkey(&key);
    return 1;
  }
  else {
    statuslinemsg("");
    int key; ck_getkey(&key);
    return 0;
  }'''

NEW = '''  if (load_console_state_smem((filename+".xw").c_str())){
    /* ESP32 launcher already acknowledged the entry gesture; do not block on
     * KhiCAS's own "Press any key" screen.  _p26.py */
    return 1;
  }
  else {
    statuslinemsg("");
    return 0;
  }'''


def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    if NEW in text:
        print("main.cc: already patched")
        return 0
    if OLD not in text:
        print("main.cc: pattern not found", file=sys.stderr)
        return 1
    SRC.write_text(text.replace(OLD, NEW, 1), encoding="utf-8", errors="surrogateescape")
    print("main.cc: patched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
