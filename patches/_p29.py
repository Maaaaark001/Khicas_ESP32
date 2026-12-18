#!/usr/bin/env python3
"""Execute stored KhiCAS scripts line by line, skipping comments.

giac parses a whole comment+statement string as 'undef' when it is passed to
do_run() as one blob (the original run_script behaviour).  Split the AppVar
text into non-empty statement lines, skip // (Xcas) and # (Python) comment
lines, and prefix each Python line with '@@' so giac's Python-compatible
translator handles assignments, ranges and comprehensions.  Idempotent.
"""
import pathlib, sys
SRC = pathlib.Path("ti-ce-main/src/main.cc")
START = "int run_script(const char* filename) {"
END = "\n}\n\nvoid load_khicas_vars"
NEW_FUNC = '''int run_script(const char* filename) {
  string s;
  if (load_script(filename,s)<=0)
    return 0;
#if defined(ESP32_PORT)
  size_t flen = filename ? strlen(filename) : 0;
  bool py = flen > 3 && strcmp(filename + flen - 3, ".py") == 0;
  int ran = 0;
  size_t len = s.size(), pos = 0;
  while (pos < len) {
    size_t end = pos;
    while (end < len && s[end] != '\\n') end++;
    size_t a = pos, b = end;
    while (a < b && (s[a] == ' ' || s[a] == '\\t' || s[a] == '\\r')) a++;
    while (b > a && (s[b-1] == ' ' || s[b-1] == '\\t' || s[b-1] == '\\r')) b--;
    if (b > a) {
      bool comment = py ? (s[a] == '#') : (s[a] == '/' && a + 1 < b && s[a+1] == '/');
      if (!comment) {
        string line = s.substr(a, b - a);
        if (py && line[0] != '@')
          line = string("@@") + line;
        do_run(line.c_str());
        ran++;
      }
    }
    pos = end < len ? end + 1 : len;
  }
  return ran ? 1 : 0; /* _p29.py */
#else
  do_run(s.c_str());
  return 1;
#endif
}'''
def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p29.py" in text:
        print("main.cc: already line-runner patched")
        return 0
    i = text.find(START)
    j = text.find(END, i)
    if i < 0 or j < 0:
        print("main.cc: run_script block not found", file=sys.stderr)
        return 1
    text = text[:i] + NEW_FUNC + text[j + len("\n}"):]
    SRC.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("main.cc: line-runner patched")
    return 0
if __name__ == "__main__":
    raise SystemExit(main())
