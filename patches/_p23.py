#!/usr/bin/env python3
"""Do not pop up the 2-D result editor for every symbolic result in 1-D mode.

When the host switches the shell to a 1-D history (Ctrl-\\ -> mi_hist2d=false,
khicas_set_linear_mode in _p21.py), mi_hist_k() returns 0 for every expression,
so mi_hist_shows() returns false.  check_do_graph() (giac-port/kdisplay.cc)
reads that as "the result is too large for the history" and opens the blocking
2-D result editor (mi_eqw_result) on every symbolic result.  Confirming that
editor with EXE reparses the result, compares it with the original gen
(`tmp!=ge` is true after the reparse), and prints it a second time: once as an
input line (left-aligned) and then again as the output line (right-aligned),
so every wide result appeared twice in the history.

In 1-D mode the history draws results as text anyway, so tell check_do_graph
that the history shows the result.  Idempotent.
"""
import pathlib
import sys

SRC = pathlib.Path("ti-ce-main/src/mathinput_glue.cc")

OLD = """bool mi_hist_shows(const char * s,int rowh,int maxrows){
  return mi_hist_k(s,true,rowh,maxrows)>0;
}"""

NEW = """bool mi_hist_shows(const char * s,int rowh,int maxrows){
  /* 1-D history (mi_hist2d false): the result is printed as text by the console;
   * returning false here made check_do_graph open the 2-D result editor for
   * every symbolic result, and accepting it with EXE printed the result twice.
   * _p23.py */
  if (!mi_hist2d || mi_python_mode())
    return true;
  return mi_hist_k(s,true,rowh,maxrows)>0;
}"""


def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    if NEW in text:
        print("mathinput_glue.cc: already patched")
        return 0
    if OLD not in text:
        print("mathinput_glue.cc: pattern not found", file=sys.stderr)
        return 1
    SRC.write_text(text.replace(OLD, NEW, 1), encoding="utf-8", errors="surrogateescape")
    print("mathinput_glue.cc: patched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
