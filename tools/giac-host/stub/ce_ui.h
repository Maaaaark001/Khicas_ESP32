#ifndef STUB_CE_UI_H
#define STUB_CE_UI_H
/* CE screen / clock / thread surface that giac calls unconditionally.
   Every entry is a no-op (or a constant) so the 9 remaining files
   compile; none of this code runs on ESP32 -- the CAS core never
   calls these paths (they are the TI-CE shell/UI layer). */
#include "sys/lcd.h"
#include <stdint.h>
#include <string>
#include <vector>
#include <map>
/* FL_* colours are plot.h Fl_Color enum values, not macros: defining
   them here would break that enum. */
#define COLOR_SELECTED 0x7FFF
#define TEXT_COLOR_BLACK 0
#define TEXT_MODE_NORMAL 0
#define MINI_REV 1
#define C58 58
#define C85 85
/* kglobal.cc spells stdostream unguarded; on ESP32_PORT it is never
   defined (global.h guards the declaration out), so alias it onto
   my_ostream (typedef of std::ostream, see giac-port/myostream.h).
   my_CERR is the uppercase spelling kglobal uses for global.h
   my_cerr extern. */
#define stdostream my_ostream
#define my_CERR my_cerr
typedef char Char;
/* clock layer */
extern unsigned rtc_Minutes;
extern unsigned rtc_Seconds;
static inline void set_time(int h,int m) { (void)h; (void)m; }
static inline unsigned millis(void) { return 0; }
static inline unsigned RTC_GetTicks(void) { return 0; }
/* thread layer */
static inline void os_wait_1ms(int ms) { (void)ms; }
/* keypad layer */
static inline int iskeydown(int k) { (void)k; return 0; }
/* 38-link get_tivar (TICE block in kidentificateur) */
static inline std::string get_tivar(const char* s) { (void)s; return std::string(); }
/* strdup: newlib declares it in <string.h>, but giac TUs include
   string.h indirectly; declare it early via the force-included header */
extern "C" char* strdup(const char* s);
static inline int Setup_GetEntry(unsigned entry) { (void)entry; return 0; }
/* pixel layer */
static inline void os_set_pixel(int x,int y,unsigned short c) { (void)x;(void)y;(void)c; }
static inline unsigned short os_get_pixel(int x,int y) { (void)x;(void)y; return 0; }
static inline void os_fill_rect(int x,int y,int w,int h,unsigned short c) { (void)x;(void)y;(void)w;(void)h;(void)c; }
/* line / rectangle / circle / arc / polygon layer */
static inline void draw_line(int x1,int y1,int x2,int y2,int c) { (void)x1;(void)y1;(void)x2;(void)y2;(void)c; }
static inline void draw_rectangle(int x,int y,int w,int h,int c) { (void)x;(void)y;(void)w;(void)h;(void)c; }
static inline void draw_circle(int x,int y,int r,int c) { (void)x;(void)y;(void)r;(void)c; }
static inline void draw_circle(int x,int y,int r,int c,bool q1,bool q2,bool q3,bool q4) { (void)x;(void)y;(void)r;(void)c;(void)q1;(void)q2;(void)q3;(void)q4; }
static inline void draw_arc(int x,int y,int rx,int ry,int c,double a1,double a2) { (void)x;(void)y;(void)rx;(void)ry;(void)c;(void)a1;(void)a2; }
static inline void draw_filled_circle(int x,int y,int r,int c) { (void)x;(void)y;(void)r;(void)c; }
static inline void draw_filled_circle(int x,int y,int r,int c,bool a,bool b) { (void)x;(void)y;(void)r;(void)c;(void)a;(void)b; }
static inline void draw_filled_polygon(const std::vector<std::vector<int> >& v,int xmin,int xmax,int ymin,int ymax,int c) { (void)v;(void)xmin;(void)xmax;(void)ymin;(void)ymax;(void)c; }
static inline void draw_polygon(std::vector<std::vector<int> >& v,int c) { (void)v;(void)c; }
static inline void draw_menu(int x) { (void)x; }
/* text layer: 5-arg (measure) and 6-arg (draw) overloads */
static inline int draw_string(int x,int y,int fg,int bg,const char* s) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }
static inline int draw_string(int x,int y,int fg,int bg,const char* s,bool) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }
static inline int draw_string_small(int x,int y,int fg,int bg,const char* s) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }
static inline int draw_string_small(int x,int y,int fg,int bg,const char* s,bool) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }
static inline int os_draw_string(int x,int y,int fg,int bg,const char* s) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }
static inline int os_draw_string(int x,int y,int fg,int bg,const char* s,bool) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }
static inline int os_draw_string_small(int x,int y,int fg,int bg,const char* s) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }
static inline int os_draw_string_small(int x,int y,int fg,int bg,const char* s,bool) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }
static inline int os_draw_string_medium(int x,int y,int fg,int bg,const char* s,int mode) { (void)x;(void)y;(void)fg;(void)bg;(void)s;(void)mode; return 0; }
static inline void Printmini(int x,int y,const Char* s,int mode) { (void)x;(void)y;(void)s;(void)mode; }
#endif
