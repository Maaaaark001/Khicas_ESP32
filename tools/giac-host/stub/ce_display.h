/* Minimal stubs for the TI-84 CE SDK surface that KhiCAS calls unconditionally. */
#pragma once
#include <stdint.h>
#include <stdarg.h>

static inline void dbg_printf(const char *fmt, ...) { (void)fmt; }
static inline void debug(const char *fmt, ...) { (void)fmt; }
static inline void debug_init(void) {}
static inline void debug_quit(void) {}

#define LCD_WIDTH_PX 320
#define LCD_HEIGHT_PX 240

typedef struct { int x, y, width, height; } area_t;
static inline void Bdisp_AllClr_VRAM(void) {}
static inline void Bdisp_SetPoint_VRAM(int x, int y, int c) { (void)x;(void)y;(void)c; }
static inline int  Bdisp_GetPoint_VRAM(int x, int y) { (void)x;(void)y; return 0; }
static inline void Bdisp_AreaClr_VRAM(const void *a) { (void)a; }
static inline void Bdisp_AreaReverseVRAM(int x1,int y1,int x2,int y2) { (void)x1;(void)y1;(void)x2;(void)y2; }
static inline void Bdisp_PutDisp_DD(void) {}
static inline void Bdisp_EnableColor(int n) { (void)n; }
static inline void Bdisp_Fill_VRAM(int c,int mode) { (void)c;(void)mode; }
static inline void Bdisp_WriteGraph_VRAM(int a,int b) { (void)a;(void)b; }
static inline void Bdisp_ReadArea_VRAM(void *a,int b,int c,int d,int e,int f) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; }
static inline void Bdisp_WriteArea_VRAM(const void *a,int b,int c,int d,int e,int f) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; }
static inline void Bdisp_ShapeToVRAM16C(void *a,int b) { (void)a;(void)b; }
static inline void Bdisp_ShapeToVRAM16(void *a) { (void)a; }
static inline void Bdisp_ShapeToVRAM(void *a,int b) { (void)a;(void)b; }
static inline void Bdisp_DrawLineVRAM(int a,int b,int c,int d) { (void)a;(void)b;(void)c;(void)d; }
static inline void Bdisp_ReadArea_VRAM(int a,int b,int c,int d,void *e) { (void)a;(void)b;(void)c;(void)d;(void)e; }
static inline void Bdisp_SetPoint_VRAM_2(int x,int y,int c) { (void)x;(void)y;(void)c; }
static inline void Bdisp_SetPoint_DD(int x,int y,int c) { (void)x;(void)y;(void)c; }
static inline void Bdisp_PutDisp_DD_stopped(void) {}
static inline int  Bdisp_GetDisp_DD(void) { return 0; }
static inline void Bdisp_AreaReverseVRAM_2(int a,int b,int c,int d) { (void)a;(void)b;(void)c;(void)d; }
static inline void PrintXY(int x,int y,const char*s,int mode) { (void)x;(void)y;(void)s;(void)mode; }
static inline void PrintMini(int x,int y,const char*s,int mode) { (void)x;(void)y;(void)s;(void)mode; }
static inline void clear_screen(void) {}
static inline void GetKey(int *key) { (void)key; }
static inline void GetKeyWait_OS(int *a,int *b,int c,int d,int *e) { (void)a;(void)b;(void)c;(void)d;(void)e; }
static inline void Bdisp_PutDispArea_DD(void *a) { (void)a; }
static inline void SetColor(int a,int b,int c) { (void)a;(void)b;(void)c; }
