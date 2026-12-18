#!/usr/bin/env python3
"""Capitalize the KhiCAS bottom softkey labels (display only).

The themed bar makes the legend prominent, so show "Algebra", "Calculus",
"Plot", "Chars" and "Eval" instead of the terse upstream lowercase labels.
Only menu titles change; the commands behind F1-F5 are untouched.  Idempotent.
"""
import pathlib
import sys

PATH = pathlib.Path("ti-ce-main/src/console.cc")


def main() -> int:
    text = PATH.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p36.py" in text:
        return 0
    pairs = (
        ("F1 algebra\\nsimplify(", "F1 Algebra\\nsimplify("),
        ("F2 calculus\\n'", "F2 Calculus\\n'"),
        ("F3  plot  \\nplot(", "F3  Plot  \\nplot("),
        ("menu += \"|  chartab \"; //     menu += adjust(menu_f3);",
         "menu += \"|  Chars   \"; // _p36.py     menu += adjust(menu_f3);"),
        ("menu += \"|   eval    \";", "menu += \"|   Eval    \"; /* _p36.py */"),
    )
    for old, new in pairs:
        if old not in text:
            print("console.cc: pattern not found: " + old[:60], file=sys.stderr)
            return 1
        text = text.replace(old, new, 1)
    PATH.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("console.cc: bottom bar labels capitalized")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
