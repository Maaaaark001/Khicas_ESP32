#!/usr/bin/env python3
"""Draw the console after a launcher boot script has finished.

do_run() updates the console history but does not refresh the screen; the prompt
loop's Console_Disp(1) only runs after the next key.  After the boot script hook
redraw the history and flush the LCD so example results are visible immediately.
Idempotent.  Run after _p27.py and _p29.py.
"""
import pathlib, sys
SRC = pathlib.Path("ti-ce-main/src/main.cc")
OLD_DECL = "extern \"C\" int ce_khicas_boot_script(void); /* _p27.py */"
NEW_DECL = OLD_DECL + "\nextern \"C\" void sync_screen(void); /* _p30.py */"
OLD_HOOK = "  ce_khicas_boot_script(); /* _p27.py */"
NEW_HOOK = '''  if (ce_khicas_boot_script()) {
    Console_Disp(1);
    sync_screen();
  } /* _p30.py */'''
def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p30.py" in text:
        print("main.cc: already boot-draw patched")
        return 0
    for old, new in ((OLD_DECL, NEW_DECL), (OLD_HOOK, NEW_HOOK)):
        if old not in text:
            print("main.cc: pattern not found: " + old, file=sys.stderr)
            return 1
        text = text.replace(old, new, 1)
    SRC.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("main.cc: boot-draw patched")
    return 0
if __name__ == "__main__":
    raise SystemExit(main())
