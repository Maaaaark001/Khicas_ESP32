#!/usr/bin/env python3
"""KhiCAS bottom softkey bar: hand the bottom legend to the ESP32 UI.

The upstream shell draws its F1-F5 legend with Printmini() into an 8-pixel
pink strip at the very bottom (y=232..239).  On the ESP32 port that strip is
replaced by the Studio's themed 20-pixel bottom bar: Printmini() is still the
trigger, but os_draw_string_small() forwards the legend text to ce_port's
menubar hook and the ce_ui layer paints the bar.  A little vertical room is
made by showing 13 console rows instead of 14 and by lifting the 2D editor's
linear hint above the new bar.  Idempotent.
"""
import pathlib
import sys

ROOT = pathlib.Path("ti-ce-main/src")


def patch_console_h() -> bool:
    path = ROOT / "console.h"
    text = path.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p32.py" in text:
        return True
    old = "  LINE_DISP_MAX = 14,"
    new = "  LINE_DISP_MAX = 13, /* _p32.py: leave room for the 20 px bottom bar */"
    if old not in text:
        print("console.h: LINE_DISP_MAX pattern not found", file=sys.stderr)
        return False
    text = text.replace(old, new, 1)
    path.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("console.h: console rows 14 -> 13")
    return True


def patch_k_csdk_c() -> bool:
    path = ROOT / "k_csdk.c"
    text = path.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p32.py" in text:
        return True
    old_decl = "#define LONG_MIN (~LONG_MAX)"
    new_decl = (old_decl + "\n"
                "#ifdef ESP32_PORT\n"
                "/* ce_port forwards the legend to the themed Studio bottom bar. */\n"
                "extern int ce_port_khicas_menubar(const char * s); /* _p32.py */\n"
                "#endif")
    old_fn = "int os_draw_string_small(int x,int y,int c,int bg,const char * s,int fake){\n"
    new_fn = (old_fn +
              "#ifdef ESP32_PORT\n"
              "  /* C58 + MINI_REV is the bottom softkey legend (pink 8 px strip).\n"
              "     Let the ESP32 UI draw its themed bar instead. */\n"
              "  if (y==C58 && bg==COLOR_SELECTED && ce_port_khicas_menubar(s))\n"
              "    return x+5*(int)strlen(s); /* _p32.py */\n"
              "#endif\n")
    for old, new in ((old_decl, new_decl), (old_fn, new_fn)):
        if old not in text:
            print("k_csdk.c: pattern not found: " + old[:60], file=sys.stderr)
            return False
        text = text.replace(old, new, 1)
    path.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("k_csdk.c: bottom legend forwarded to ce_port")
    return True


def patch_mathinput_edit() -> bool:
    path = ROOT / "mathinput_edit.cc"
    text = path.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p32.py" in text:
        return True
    old = "static const int MIE_X0=0,MIE_X1=LCD_WIDTH_PX,MIE_Y0=STATUS_AREA_PX+2,MIE_Y1=C58,MIE_TXT=C58+3,MIE_BOT=C58+STATUS_AREA_PX;"
    new = "static const int MIE_X0=0,MIE_X1=LCD_WIDTH_PX,MIE_Y0=STATUS_AREA_PX+2,MIE_Y1=C58-10,MIE_TXT=C58-7,MIE_BOT=C58+6; /* _p32.py: bottom bar starts at C58+6 */"
    if old not in text:
        print("mathinput_edit.cc: MIE layout pattern not found", file=sys.stderr)
        return False
    text = text.replace(old, new, 1)
    path.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("mathinput_edit.cc: 2D hint lifted above the bottom bar")
    return True


def main() -> int:
    ok = all((patch_console_h(), patch_k_csdk_c(), patch_mathinput_edit()))
    if not ok:
        return 1
    print("KhiCAS bottom bar hook patched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
