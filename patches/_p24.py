#!/usr/bin/env python3
"""Relax KhiCAS XLIGHT cuts on the ESP32 build (ESP32_PORT).

ti-ce-giac compiles with -DXLIGHT, which strips large parts of giac to fit the
TI-84 Plus CE: definite integrals/sums (kintgab), full ODE solvers (kdesolve),
erf/Psi/Zeta support (kgen/kintg/kusal/series), most special functions and
distributions, Cholesky/QR/SVD/LLL, modular solving, integer charpoly, etc.
The ESP32-S3 has ~1 MB of free app flash and far more RAM/CPU than the CE, so
keep XLIGHT semantics for every other target but select the full branch when
ESP32_PORT is defined.

  #ifdef  XLIGHT  ->  #if defined(XLIGHT) && !defined(ESP32_PORT)
  #ifndef XLIGHT  ->  #if !defined(XLIGHT) || defined(ESP32_PORT)

kplot.cc/khelp.cc stay trimmed (the KhiCAS shell has its own plotting UI),
and kprog.cc is handled selectively (its python=1 / help / tilocal bits stay).
Idempotent.
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
GIAC = ROOT / "giac-port"

# every file whose XLIGHT guards should pick the full branch on ESP32
ALL_FILES = [
    "kdesolve.cc", "kgausspol.cc", "kgen.cc", "kintg.cc", "kintgab.cc",
    "kmaple.cc", "kmisc.cc", "kmodpoly.cc", "kmoyal.cc", "kpermu.cc",
    "kseries.cc", "ksolve.cc", "ksubst.cc", "kti89.cc", "kusual.cc",
    "kvecteur.cc", "solve.h", "threaded.h", "usual.h",
]

IFDEF_NEW = "#if defined(XLIGHT) && !defined(ESP32_PORT)"
IFNDEF_NEW = "#if !defined(XLIGHT) || defined(ESP32_PORT)"

# kprog.cc targeted snippets: (old, new)
KPROG_PAIRS = [
    ("#ifndef XLIGHT\n    int nd=is_distribution(args);",
     IFNDEF_NEW + "\n    int nd=is_distribution(args);"),
    ("#ifndef XLIGHT\n      if ((nd=is_distribution(v[0]))){",
     IFNDEF_NEW + "\n      if ((nd=is_distribution(v[0]))){"),
    ("gen _member(const gen & args,GIAC_CONTEXT){\n#ifdef XLIGHT",
     "gen _member(const gen & args,GIAC_CONTEXT){\n" + IFDEF_NEW),
    ("#ifndef XLIGHT\n  gen _heapify(",
     IFNDEF_NEW + "\n  gen _heapify("),
]


# guards in kmisc.cc belonging to giac's own plot helpers (they clash with
# ti-ce-main/src/console.h draw_arc and are not in the restored command table)
KMISC_KEEP_TRIM = ("if (arc){", "ploarea(polygone)")


def patch_all():
    changed_files = 0
    total = 0
    for name in ALL_FILES:
        p = GIAC / name
        text = p.read_text(encoding="utf-8", errors="surrogateescape")
        lines = text.split("\n")
        out = []
        n = 0
        for idx, line in enumerate(lines):
            s = line.lstrip()
            indent = line[:len(line) - len(s)]
            # look ahead for plot-only guards that must stay trimmed
            keep = False
            if name == "kmisc.cc":
                look = "\n".join(lines[idx + 1:idx + 8])
                if any(k in look for k in KMISC_KEEP_TRIM):
                    keep = True
            if s.startswith("#ifdef XLIGHT"):
                rest = s[len("#ifdef XLIGHT"):]
                newline = indent + IFDEF_NEW + rest
                if keep:
                    newline = indent + "#ifdef XLIGHT" + rest
                if newline != line:
                    n += 1
                out.append(newline)
            elif s.startswith("#ifndef XLIGHT"):
                rest = s[len("#ifndef XLIGHT"):]
                newline = indent + IFNDEF_NEW + rest
                if keep:
                    newline = indent + "#ifndef XLIGHT" + rest
                if newline != line:
                    n += 1
                out.append(newline)
            elif s.startswith(IFDEF_NEW) and keep:
                out.append(indent + "#ifdef XLIGHT"); n += 1
            elif s.startswith(IFNDEF_NEW) and keep:
                out.append(indent + "#ifndef XLIGHT"); n += 1
            else:
                out.append(line)
        if n:
            p.write_text("\n".join(out), encoding="utf-8", errors="surrogateescape")
            changed_files += 1
            total += n
            print("%-16s %d guard(s) relaxed" % (name, n))
    print("blanket: %d files, %d guards" % (changed_files, total))


def patch_kglobal():
    """ESP32 uses a writable debug_infolevel (relaxed code sets it)."""
    ok = True
    # 1) definition in kglobal.cc
    p = GIAC / "kglobal.cc"
    text = p.read_text(encoding="utf-8", errors="surrogateescape")
    old = "#ifdef TICE // Temporary\n  const int debug_infolevel=0;"
    new = "#if defined(TICE) && !defined(ESP32_PORT) // Temporary\n  const int debug_infolevel=0;"
    if new not in text:
        if old not in text:
            print("kglobal.cc: debug_infolevel guard anchor missing", file=sys.stderr)
            ok = False
        else:
            p.write_text(text.replace(old, new, 1), encoding="utf-8", errors="surrogateescape")
            print("kglobal.cc: debug_infolevel writable on ESP32")
    # 2) matching extern declarations in headers
    for h in ("global.h", "threaded.h", "monomial.h"):
        hp = GIAC / h
        ht = hp.read_text(encoding="utf-8", errors="surrogateescape")
        ho = "#ifdef TICE\n  extern const int debug_infolevel;"
        hn = "#if defined(TICE) && !defined(ESP32_PORT)\n  extern const int debug_infolevel;"
        if hn in ht:
            continue
        if ho not in ht:
            print("%s: extern debug_infolevel anchor missing" % h, file=sys.stderr)
            ok = False
            continue
        hp.write_text(ht.replace(ho, hn, 1), encoding="utf-8", errors="surrogateescape")
        print("%s: extern debug_infolevel writable on ESP32" % h)
    return ok


def patch_limits():
    """Raise the TI-84 list/sum cap (LIST_SIZE_LIMIT=800 in KhiCAS) on ESP32:
    sum(k,k,1,1000) and seq/lists larger than 800 were rejected as
    'Invalid dimension'."""
    p = GIAC / "kglobal.cc"
    text = p.read_text(encoding="utf-8", errors="surrogateescape")
    old = "  int LIST_SIZE_LIMIT = 800 ;"
    new = ("#ifdef ESP32_PORT\n"
           "  int LIST_SIZE_LIMIT = 10000 ; // KhiCAS uses 800 (TI-84 CE); 8 MB PSRAM\n"
           "#else\n"
           "  int LIST_SIZE_LIMIT = 800 ;\n"
           "#endif")
    if new in text:
        return True
    if old not in text:
        print("kglobal.cc: LIST_SIZE_LIMIT anchor missing", file=sys.stderr)
        return False
    p.write_text(text.replace(old, new, 1), encoding="utf-8", errors="surrogateescape")
    print("kglobal.cc: LIST_SIZE_LIMIT = 10000 on ESP32")
    return True


def patch_sheet():
    """WITH_SHEET code compiled for the first time on ESP32: fix string/char* mismatch."""
    p = GIAC / "kdisplay.cc"
    text = p.read_text(encoding="utf-8", errors="surrogateescape")
    old = "save_sheet_to(t,t.filename,contextptr);"
    new = "save_sheet_to(t,t.filename.c_str(),contextptr);"
    if new in text:
        return True
    if old not in text:
        print("kdisplay.cc: save_sheet_to anchor missing", file=sys.stderr)
        return False
    p.write_text(text.replace(old, new, 1), encoding="utf-8", errors="surrogateescape")
    print("kdisplay.cc: save_sheet_to filename.c_str()")
    return True


def patch_kprog():
    p = GIAC / "kprog.cc"
    text = p.read_text(encoding="utf-8", errors="surrogateescape")
    changed = 0
    for old, new in KPROG_PAIRS:
        if new in text:
            continue
        if old not in text:
            print("kprog.cc: anchor missing: %r" % old[:60], file=sys.stderr)
            return False
        text = text.replace(old, new, 1)
        changed += 1
    if changed:
        p.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("kprog.cc: %d targeted guard(s) relaxed" % changed)
    return True


def main():
    patch_all()
    ok = patch_kglobal() and patch_limits() and patch_sheet() and patch_kprog()
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
