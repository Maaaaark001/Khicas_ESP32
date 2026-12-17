#!/usr/bin/env python3
"""Patch giac/shell for the ESP32 port (M5 round 2).

1. kintg.cc: the XLIGHT build disables the quadratic-sqrt integration branch
   (integrate(sqrt(1-x^2),x) and friends return unevaluated). ESP32 has the
   flash budget, so re-enable it for ESP32_PORT only.
2. kgen.cc: drop the per-parse debug spam (parse begin/end, taille/type) on
   ESP32 so the serial line stays clean for the PC helper and tests.
3. main.cc: mirror each evaluated result as "#KRES\\t<expr>\\t<result>\\n" on
   the serial line (ce_result_report), so the host can read results as text.

Idempotent.
"""
import pathlib
import sys

KINTG = pathlib.Path("giac-port/kintg.cc")
KGEN = pathlib.Path("giac-port/kgen.cc")
MAIN = pathlib.Path("ti-ce-main/src/main.cc")


def patch(path, pairs):
    text = path.read_text(encoding="utf-8", errors="surrogateescape")
    changed = False
    for tag, old, new in pairs:
        if new in text:
            continue
        if old not in text:
            print("%s: anchor for %s not found" % (path, tag), file=sys.stderr)
            return False
        text = text.replace(old, new, 1)
        changed = True
    if changed:
        path.write_text(text, encoding="utf-8", errors="surrogateescape")
        print("%s: patched" % path)
    else:
        print("%s: already patched" % path)
    return True


# --------------------------------------------------------------- kintg.cc ----
INTEGRATE_SQRT_OLD = """      if (
#ifdef XLIGHT
          0
#else
          d==2 && is_constant_wrt(fr_d,gen_x,contextptr)
#endif
          ){
"""

INTEGRATE_SQRT_NEW = """      if (
#if defined(XLIGHT) && !defined(ESP32_PORT)
          0
#else
          d==2 && is_constant_wrt(fr_d,gen_x,contextptr)
#endif
          ){
"""

# --------------------------------------------------------------- kgen.cc ----
KGEN_OLD = """      dbg_printf("parse begin\\n");
      res=giac_yyparse(scanner);
      dbg_printf("parse end\\n");
      if (1){
        gen pg=parsed_gen(contextptr);
        dbg_printf("taille %i type %i\\n",taille(pg,256),pg.type);
        dbg_printf("%s\\n",pg.print(contextptr).c_str());
      }
"""

KGEN_NEW = """#ifndef ESP32_PORT
      dbg_printf("parse begin\\n");
#endif
      res=giac_yyparse(scanner);
#ifndef ESP32_PORT
      dbg_printf("parse end\\n");
      if (1){
        gen pg=parsed_gen(contextptr);
        dbg_printf("taille %i type %i\\n",taille(pg,256),pg.type);
        dbg_printf("%s\\n",pg.print(contextptr).c_str());
      }
#endif
"""

# --------------------------------------------------------------- main.cc ----
MAIN_OLD = """    do_eval(g);
    char * thumb=0;
"""

MAIN_NEW = """    do_eval(g);
#ifdef ESP32_PORT
    {
      if (taille(g,256)>=256)
        ce_result_report(buf,"Done");
      else {
        std::string _kres=g.print(contextptr);
        ce_result_report(buf,_kres.c_str());
      }
    }
#endif
    char * thumb=0;
"""

MAIN_DECL_OLD = """void do_run(const char * s){
"""

MAIN_DECL_NEW = """#ifdef ESP32_PORT
extern "C" void ce_result_report(const char *expr, const char *res);
#endif
void do_run(const char * s){
"""


def main():
    ok = patch(KINTG, [("integrate_sqrt xlight", INTEGRATE_SQRT_OLD, INTEGRATE_SQRT_NEW)])
    ok = patch(KGEN, [("parse debug", KGEN_OLD, KGEN_NEW)]) and ok
    ok = patch(MAIN, [("result report", MAIN_OLD, MAIN_NEW),
                      ("result report decl", MAIN_DECL_OLD, MAIN_DECL_NEW)]) and ok
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
