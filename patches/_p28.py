#!/usr/bin/env python3
"""Make the serial key hook accept KEY_CTRL_LEFT (= 0).

ce_input_key() now returns -1 when its queue is empty, because KEY_CTRL_LEFT is
0 and the previous 'if (pk) return pk' check silently discarded every left-arrow
press.  getkey() must forward 0 as a real key; ck_getkey()/GetKey() block until a
key arrives, so 0 is not confused with an empty poll there.  Idempotent.
"""
import pathlib, sys
SRC = pathlib.Path("ti-ce-main/src/k_csdk.c")
OLD = "{ int pk=ce_input_key(); if (pk) return pk; }"
NEW = "{ int pk=ce_input_key(); if (pk>=0) return pk; } /* _p28.py: left=0 */"
def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p28.py" in text:
        print("k_csdk.c: already patched")
        return 0
    if OLD not in text:
        print("k_csdk.c: pattern not found", file=sys.stderr)
        return 1
    text = text.replace(OLD, NEW, 1)
    text = text.replace("/* ce_input.c: the next KhiCAS key code from the serial line, 0 when idle. */",
                        "/* ce_input.c: next KhiCAS key code from the serial line, -1 when idle. */")
    SRC.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("k_csdk.c: patched")
    return 0
if __name__ == "__main__":
    raise SystemExit(main())
