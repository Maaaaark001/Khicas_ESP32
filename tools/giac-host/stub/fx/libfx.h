#ifndef STUB_FX_LIBFX_H
#define STUB_FX_LIBFX_H
#include <stdint.h>
#define LCD_WIDTH_PX 320
#define LCD_HEIGHT_PX 240
#define STATUS_AREA_PX 24
#define COLOR_WHITE 65535
#define COLOR_BLACK 0
#define COLOR_SELECTED 52857
#define MINI_REV 4
#define KEY_CTRL_EXE 4
#define KEY_CTRL_F1 5
#define KEY_CTRL_F2 6
#define KEY_CTRL_F3 7
#define KEY_CTRL_F4 8
#define KEY_CTRL_F5 9
#define KEY_CTRL_F6 10
#define KEY_CTRL_DOWN 2
#define KEY_CTRL_UP 1
#define KEY_CTRL_LEFT 0
#define KEY_CTRL_RIGHT 3
#define KEY_CTRL_EXIT 11
#define KEY_CTRL_AC 12
#ifdef __cplusplus
 extern "C" {
#endif
typedef uint16_t Char;
void PrintXY(int,int,const Char*,int,int);
void Printmini(int,int,const Char*,int);
int GetKey(void*);
void os_draw_string_medium(int,int,int,int,const char*,int);
void os_fill_rect(int,int,int,int,int);
void os_wait_1ms(int);
#ifdef __cplusplus
}
#endif
#endif
