#!/usr/bin/env python3
"""Keep the KhiCAS graph viewport above the 20 px themed softkey bar.

The Studio bottom bar covers y=220..239.  Graph2d used the full 240 px screen
(LCD_HEIGHT_PX-STATUS_AREA_PX=222), so curves, the x-axis and tick labels were
drawn under the bar.  Reserve the bottom 20 px for graph layout/scaling and
trace coordinates.  Idempotent."""
import pathlib
import sys

PATH = pathlib.Path("giac-port/kdisplay.cc")


def main() -> int:
    text = PATH.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p38.py" in text:
        return 0
    marker_old = "#include <sys/lcd.h>\n"
    marker_new = (
        marker_old +
        "\n// _p38.py: keep graphs above the 20 px themed softkey bar (y=220..239)\n"
        "#define KHICAS_PLOT_HEIGHT (LCD_HEIGHT_PX - STATUS_AREA_PX - 20)\n"
    )
    replacements = [
        ("double h=LCD_HEIGHT_PX-STATUS_AREA_PX;",
         "double h=KHICAS_PLOT_HEIGHT;"),
        ("y_scale=(LCD_HEIGHT_PX-STATUS_AREA_PX)/(window_ymax-window_ymin);",
         "y_scale=KHICAS_PLOT_HEIGHT/(window_ymax-window_ymin);"),
        ("int mxw=LCD_WIDTH_PX,myw=LCD_HEIGHT_PX-STATUS_AREA_PX;",
         "int mxw=LCD_WIDTH_PX,myw=KHICAS_PLOT_HEIGHT;"),
        ("int horizontal_pixels=LCD_WIDTH_PX,vertical_pixels=LCD_HEIGHT_PX-STATUS_AREA_PX,",
         "int horizontal_pixels=LCD_WIDTH_PX,vertical_pixels=KHICAS_PLOT_HEIGHT,"),
    ]
    if marker_old not in text:
        print("kdisplay.cc: include marker not found", file=sys.stderr)
        return 1
    text = text.replace(marker_old, marker_new, 1)
    for old, new in replacements:
        if old not in text:
            print("kdisplay.cc: pattern not found: " + old, file=sys.stderr)
            return 1
        text = text.replace(old, new)
    PATH.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("kdisplay.cc: graph viewport reserved 20 px for bottom bar")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())