#!/usr/bin/env python3
"""Patch ti-ce-main/src/k_csdk.c so sync_screen() pushes the CE framebuffer.

On the CE the LCD controller scans lcd_Ram continuously, so sync_screen() is a
no-op there (it only waits for the next refresh). Here the panel is driven over
SPI and nothing displays the buffer unless somebody copies it out, which is why
the screen stayed blank after KhiCAS started.

Idempotent.
"""
import pathlib
import sys

SRC = pathlib.Path("ti-ce-main/src/k_csdk.c")

OLD = """void sync_screen(){
  //gfx_Wait();
  // gfx_BlitBuffer(); // shoud be done if gfx_SetDrawBuffer() is active;
}"""

NEW = """#ifdef ESP32_PORT
extern void ce_screen_flush(void);
#endif

void sync_screen(){
#ifdef ESP32_PORT
  /* No LCD controller scans lcd_Ram here: copy it to the panel. */
  ce_screen_flush();
#endif
  //gfx_Wait();
  // gfx_BlitBuffer(); // shoud be done if gfx_SetDrawBuffer() is active;
}"""


def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    if "ce_screen_flush" in text:
        print("k_csdk.c: sync_screen already patched")
        return 0
    if OLD not in text:
        print("k_csdk.c: sync_screen pattern not found", file=sys.stderr)
        return 1
    SRC.write_text(text.replace(OLD, NEW, 1), encoding="utf-8", errors="surrogateescape")
    print("k_csdk.c: sync_screen patched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
