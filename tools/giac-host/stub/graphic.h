#ifndef STUB_GRAPHIC_H
#define STUB_GRAPHIC_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void vGL_Initialize(void);
void vGL_End(void);
void vGL_putString(int x0,int y0,const char *s,unsigned char fg,unsigned char bg,int fontSize);
void vGL_set_pixel(unsigned x,unsigned y,int c);
int vGL_get_pixel(unsigned int x,unsigned int y);
void vGL_setArea(unsigned int x0,unsigned int y0,unsigned int x1,unsigned int y1,unsigned int color);
void vGL_clearArea(unsigned int x0,unsigned int y0,unsigned int x1,unsigned int y1);
#ifdef __cplusplus
}
#endif
#endif
