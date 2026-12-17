#!/usr/bin/env python3
"""Add a serial control hook for the 2D-history/linear-input mode.

Hosts that type expressions linearly over the serial console need the edit
line to stay 1-D (otherwise the first key opens the 2D template editor and
`/` starts a fraction template).  ce_input.c intercepts Ctrl-\\ (0x1c) to force
1-D mode and Ctrl-^ (0x1e) to restore 2D history; both call this helper.
Idempotent.
"""
import pathlib
import sys

PATH = pathlib.Path("ti-ce-main/src/mathinput_glue.cc")

OLD = "bool mi_hist2d=true; // the history drawn in 2D (Config menu, console.cc); 1D: more lines visible\n"
NEW = OLD + """
extern "C" void khicas_set_linear_mode(int linear) {
    mi_hist2d = linear ? false : true;
}
"""


def main():
    text = PATH.read_text(encoding="utf-8", errors="surrogateescape")
    if "khicas_set_linear_mode" in text:
        print("%s: already patched" % PATH)
        return 0
    if OLD not in text:
        print("%s: anchor not found" % PATH, file=sys.stderr)
        return 1
    PATH.write_text(text.replace(OLD, NEW, 1), encoding="utf-8", errors="surrogateescape")
    print("%s: patched" % PATH)
    return 0


if __name__ == "__main__":
    sys.exit(main())
