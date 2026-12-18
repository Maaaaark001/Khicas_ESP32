#!/usr/bin/env python3
"""Flush the ce_fs AppVar cache on explicit saves only.

KhiCAS calls save_console_state_smem("session.xw") before EVERY command, so
flushing in write_file() costs ~500 ms per calculation.  Flush instead at the
explicit save points: save() (session save / "=>" / quit) and save_script()
(editor save).  The pre-command autosave stays cached and is flushed on exit
by app_main or at the next explicit save.  Idempotent.
"""
import pathlib, sys
MAIN = pathlib.Path("ti-ce-main/src/main.cc")
FILE = pathlib.Path("ti-ce-main/src/file.cc")
def patch_main() -> bool:
    text = MAIN.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p31.py" in text:
        return True
    old_decl = "extern \"C\" void sync_screen(void); /* _p30.py */"
    new_decl = old_decl + "\nextern \"C\" void ce_fs_flush_all(void); /* _p31.py */"
    old_save = "  save_console_state_smem((filename+\".xw\").c_str()); \n  if (edptr)"
    new_save = ("  save_console_state_smem((filename+\".xw\").c_str()); \n"
                "#ifdef ESP32_PORT\n  ce_fs_flush_all(); /* _p31.py: explicit save must reach FAT now */\n#endif\n"
                "  if (edptr)")
    for old, new in ((old_decl, new_decl), (old_save, new_save)):
        if old not in text:
            print("main.cc: pattern not found: " + old[:60], file=sys.stderr)
            return False
        text = text.replace(old, new, 1)
    MAIN.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("main.cc: save flush patched")
    return True
def patch_file() -> bool:
    text = FILE.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p31.py" in text:
        return True
    old_inc = "using namespace std;\nconstexpr const int xwaspy_shift=33;"
    new_inc = "using namespace std;\nextern \"C\" void ce_fs_flush_all(void); /* _p31.py */\nconstexpr const int xwaspy_shift=33;"
    old_fn = "bool save_script(const char * filename,const string & s){\n  return write_file(filename_script(filename).c_str(),s.c_str());\n}"
    new_fn = ("bool save_script(const char * filename,const string & s){\n"
              "  bool ok=write_file(filename_script(filename).c_str(),s.c_str());\n"
              "  ce_fs_flush_all(); /* _p31.py: persist saved scripts immediately */\n"
              "  return ok;\n}")
    for old, new in ((old_inc, new_inc), (old_fn, new_fn)):
        if old not in text:
            print("file.cc: pattern not found: " + old[:60], file=sys.stderr)
            return False
        text = text.replace(old, new, 1)
    FILE.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("file.cc: save_script flush patched")
    return True
def main() -> int:
    ok1 = patch_main()
    ok2 = patch_file()
    if not (ok1 and ok2):
        return 1
    print("session/script save flush patched")
    return 0
if __name__ == "__main__":
    raise SystemExit(main())