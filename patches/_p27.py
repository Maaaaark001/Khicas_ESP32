#!/usr/bin/env python3
"""Run launcher scripts from the KhiCAS shell and enable Python-compatible .py files.

1. ce_khicas_boot_script() is called once after main1() initializes the console.
   firmware/components/khicas/khicas_glue.cc stores the filename requested by
   ce_ui and returns the script's result through that hook.
2. run_script() prefixes a stored .py script with '@@' so giac's Python-compatible
   translator handles assignments, ranges and list comprehensions.
Idempotent: run from the repository root with python patches/_p27.py.
"""
import pathlib
import sys

SRC = pathlib.Path("ti-ce-main/src/main.cc")

OLD_DECL = "using namespace std;"
NEW_DECL = '''using namespace std;

#if defined(ESP32_PORT)
extern "C" int ce_khicas_boot_script(void); /* _p27.py */
#endif'''

OLD_BOOT = '''  init_locale();
  // { statuslinemsg("after console init"); int key; GetKey(&key); }'''
NEW_BOOT = '''  init_locale();
#if defined(ESP32_PORT)
  /* Launcher may have requested an example/script; run it before the prompt. */
  ce_khicas_boot_script(); /* _p27.py */
#endif
  // { statuslinemsg("after console init"); int key; GetKey(&key); }'''

OLD_RUN = '''int run_script(const char* filename) {
  string s;
  if (load_script(filename,s)<=0)
    return 0;
  do_run(s.c_str());
  return 1;
}'''
NEW_RUN = '''int run_script(const char* filename) {
  string s;
  if (load_script(filename,s)<=0)
    return 0;
#if defined(ESP32_PORT)
  /* Stored .py appvars use giac's Python-compatible translator. */
  size_t flen = filename ? strlen(filename) : 0;
  if (flen > 3 && strcmp(filename + flen - 3, ".py") == 0 && !s.empty() && s[0] != '@')
    s = string("@@") + s; /* _p27.py */
#endif
  do_run(s.c_str());
  return 1;
}'''

def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p27.py" in text:
        print("main.cc: already patched")
        return 0
    for name, old, new in (("decl", OLD_DECL, NEW_DECL),
                           ("boot", OLD_BOOT, NEW_BOOT),
                           ("run_script", OLD_RUN, NEW_RUN)):
        if old not in text:
            print(f"main.cc: {name} pattern not found", file=sys.stderr)
            return 1
        text = text.replace(old, new, 1)
    SRC.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("main.cc: patched")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
