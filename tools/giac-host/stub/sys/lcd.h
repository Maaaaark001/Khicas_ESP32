#ifndef STUB_SYS_LCD_H
#define STUB_SYS_LCD_H
/* Macros only: the Print*, draw_line and Char decls moved out --
   their C-linkage decls clashed with the C++ inline stubs. drawRectangle
   stays: kmisc.cc defines it, kdisplay.cc calls it. */
#define LCD_WIDTH_PX 320
#define LCD_HEIGHT_PX 240
#define STATUS_AREA_PX 24
#define COLOR_WHITE 65535
#define COLOR_BLACK 0
#define COLOR_RED (31<<11)
void drawRectangle(int,int,int,int,int);
extern unsigned char lcd_Ram[320*240];
#endif
