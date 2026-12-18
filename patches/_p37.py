#!/usr/bin/env python3
"""Theme KhiCAS popup menus and keep them above the Studio bottom bar.

With the 20 px themed softkey bar (y=220..239) the stock KhiCAS File menu
(height 12 rows x 18 px, starting at y=20) drew its last row under the bar.
Clip every menu to the area above y=220 and, for normal menus, hand the panel,
rows and scrollbar to the ce_port/ce_ui themed menu hooks.  Idempotent.
"""
import pathlib
import sys

PATH = pathlib.Path("ti-ce-main/src/menufr.cc")


def main() -> int:
    text = PATH.read_text(encoding="utf-8", errors="surrogateescape")
    if "_p37.py" in text:
        return 0
    decl_old = "void fix_f(int & key){\n"
    decl_new = (
        "#ifdef ESP32_PORT\n"
        "extern \"C\" {\n"
        "int ce_port_khicas_menu_available(void);\n"
        "int ce_port_khicas_menu_panel(int x,int y,int w,int h,const char *title);\n"
        "int ce_port_khicas_menu_row(int x,int y,int w,int h,const char *text,int selected,int check,int is_separator);\n"
        "int ce_port_khicas_menu_scrollbar(int x,int y,int w,int h,int total,int visible,int top);\n"
        "}\n"
        "#define KHICAS_MENU_BOTTOM 220\n"
        "#define KHICAS_MENU_ROW_H 17\n"
        "#endif\n\n"
        "void fix_f(int & key){\n"
    )
    geom_old = ("  if (showtitle) {\n"
                "    itemsStartY++;\n"
                "    itemsHeight--;\n"
                "  }\n")
    geom_new = geom_old + (
        "#ifdef ESP32_PORT\n"
        "  const bool espMenuHook = (menu->type == MENUTYPE_NORMAL && icontable == nullptr && menu->pBaRtR == 0 && ce_port_khicas_menu_available());\n"
        "  const int espPanelX = fontwidth * (menu->startX - 2);\n"
        "  const int espPanelY = C10 * menu->startY + STATUS_AREA_PX;\n"
        "  const int espPanelW = fontwidth * (menu->width + 2) + ((menu->scrollbar && menu->scrollout) ? C6 : 0);\n"
        "  const int espTitleH = showtitle ? 18 : 0;\n"
        "  const int espBottomLimit = KHICAS_MENU_BOTTOM;\n"
        "  {\n"
        "    const int maxItems = espMenuHook\n"
        "      ? (KHICAS_MENU_BOTTOM - espPanelY - 6 - espTitleH) / KHICAS_MENU_ROW_H\n"
        "      : (KHICAS_MENU_BOTTOM - espPanelY - 4 - espTitleH) / C10;\n"
        "    if (maxItems >= 1 && itemsHeight > maxItems)\n"
        "      itemsHeight = maxItems;\n"
        "  }\n"
        "  const int espPanelH = espTitleH + itemsHeight * KHICAS_MENU_ROW_H + 6;\n"
        "#else\n"
        "  const int espBottomLimit = LCD_HEIGHT_PX - 8;\n"
        "#endif\n"
    )
    clear_old = ("      const int x=fontwidth*(menu->startX-2), y=C10*(menu->miniMiniTitle ? itemsStartY:menu->startY)+STATUS_AREA_PX, w=fontwidth*(menu->width+2)+((menu->scrollbar && menu->scrollout)?C6:0), h=C10*menu->height-(menu->miniMiniTitle ? C10:0);\n")
    clear_new = ("      const int x=fontwidth*(menu->startX-2), y=C10*(menu->miniMiniTitle ? itemsStartY:menu->startY)+STATUS_AREA_PX, w=fontwidth*(menu->width+2)+((menu->scrollbar && menu->scrollout)?C6:0), h=C10*itemsHeight;\n")
    limit_old = "      const bool recadre=ybot>LCD_HEIGHT_PX-8;\n      drawRectangle(x,giacmax(y,STATUS_AREA_PX),w,recadre?h-(ybot-(LCD_HEIGHT_PX-8)):h, _WHITE);\n"
    limit_new = "      const bool recadre=ybot>espBottomLimit;\n      drawRectangle(x,giacmax(y,STATUS_AREA_PX),w,recadre?h-(ybot-espBottomLimit):h, _WHITE);\n"
    limit2_old = "      if (recadre)\n        ybot=LCD_HEIGHT_PX-8;\n"
    limit2_new = "      if (recadre)\n        ybot=espBottomLimit;\n"
    draw_old = "    // Clear the area of the screen we are going to draw on\n    if (fullRedraw && 0 == menu->pBaRtR){\n"
    draw_new = (
        "#ifdef ESP32_PORT\n"
        "    if (espMenuHook) { /* _p37.py: themed popup menu */\n"
        "      ce_port_khicas_menu_panel(espPanelX, espPanelY, espPanelW, espPanelH, showtitle ? menu->title : nullptr);\n"
        "      for (int curitem = menu->scroll; curitem < menu->numitems && curitem < menu->scroll + itemsHeight; curitem++) {\n"
        "        char menuitem[256] = \"\";\n"
        "        int cur = curitem + 1;\n"
        "        if (menu->numitems >= 100) {\n"
        "          strcpy(menuitem, \"  \");\n"
        "          strncpy(menuitem + 2, menu->items[curitem].text, sizeof(menuitem) - 3);\n"
        "        } else if (menu->numitems < 10) {\n"
        "          menuitem[0] = '0' + cur;\n"
        "          menuitem[1] = ' ';\n"
        "          strncpy(menuitem + 2, menu->items[curitem].text, sizeof(menuitem) - 3);\n"
        "        } else {\n"
        "          menuitem[0] = cur >= 10 ? ('0' + (cur / 10)) : ' ';\n"
        "          menuitem[1] = '0' + (cur % 10);\n"
        "          menuitem[2] = ' ';\n"
        "          strncpy(menuitem + 3, menu->items[curitem].text, sizeof(menuitem) - 4);\n"
        "        }\n"
        "        int check = -1;\n"
        "        if (menu->items[curitem].type == MENUITEM_CHECKBOX)\n"
        "          check = menu->items[curitem].value == MENUITEM_VALUE_CHECKED ? 1 : 0;\n"
        "        int sep = menu->items[curitem].type == MENUITEM_SEPARATOR ? 1 : 0;\n"
        "        int rowY = espPanelY + espTitleH + 3 + (curitem - menu->scroll) * KHICAS_MENU_ROW_H;\n"
        "        ce_port_khicas_menu_row(espPanelX, rowY, espPanelW, KHICAS_MENU_ROW_H, menuitem,\n"
        "                                menu->selection == curitem + 1, check, sep);\n"
        "      }\n"
        "      if (menu->scrollbar)\n"
        "        ce_port_khicas_menu_scrollbar(espPanelX, espPanelY + espTitleH + 3, espPanelW,\n"
        "                                      itemsHeight * KHICAS_MENU_ROW_H, menu->numitems,\n"
        "                                      itemsHeight, menu->scroll);\n"
        "    } else\n"
        "#endif\n"
        "    {\n"
        "    // Clear the area of the screen we are going to draw on\n"
        "    if (fullRedraw && 0 == menu->pBaRtR){\n"
    )
    close_old = "    drawnSelection=menu->selection;\n    drawnScroll=menu->scroll;\n    keywordChanged=false;\n"
    close_new = "    }\n    drawnSelection=menu->selection;\n    drawnScroll=menu->scroll;\n    keywordChanged=false;\n"
    for name, old, new in (
        ("decl", decl_old, decl_new),
        ("geom", geom_old, geom_new),
        ("clear", clear_old, clear_new),
        ("limit", limit_old, limit_new),
        ("limit2", limit2_old, limit2_new),
        ("draw", draw_old, draw_new),
        ("close", close_old, close_new),
    ):
        if old not in text:
            print("menufr.cc: pattern not found: " + name, file=sys.stderr)
            return 1
        text = text.replace(old, new, 1)
    PATH.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("menufr.cc: themed popup menu hooks + 220px clip applied")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
