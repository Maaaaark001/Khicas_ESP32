"""Patch set 7 (v5): make the remaining 9 giac files compile on ESP32.

- input_lexer.cc: flex wrapper takes const char*, pass lexer_string.c_str()
- giac-port/myostream.h: my_ostream becomes a typedef of std::ostream
  (kglobal.cc:1086 assigns &cout to a stdostream*/my_ostream*, which the
  class-based real header rejects; quoted includes from first.h resolve to
  giac-port/myostream.h before -I dirs, so the header must be patched)
- stub headers rewritten wholesale on every run (idempotent):
  tools/giac-host/stub/sys/keypadc.h  KEY_* codes + kb_Data (kglobal/kti89/kdisplay/kprog)
  tools/giac-host/stub/ustl.h         ustl:: -> std:: aliases (kdisplay/kglobal/kprog)
  tools/giac-host/stub/textGUI.h      wrapper: lcd macros first, real ti-ce textGUI.h, #undef std
  tools/giac-host/stub/menuGUI.h      Menu/MenuItem/doMenu minimal declarations
  tools/giac-host/stub/ce_ui.h        CE draw/clock/thread stubs + stdostream/my_CERR
  tools/giac-host/stub/sys/lcd.h      macros + drawRectangle only (Print*, draw_line, Char clash)
  tools/giac-host/stub/sys/rtc.h      rtc_Minutes/rtc_Seconds only (RTC_GetTicks lives in ce_ui.h)
- edits tools/giac-host/stub/ce_display.h: GetKey(int*) instead of GetKey(void)
- edits tools/giac-host/stub/giac_esp32.h: force-include the new stubs
"""
import os

def rw(p, pairs):
    s = open(p, encoding='utf-8', errors='replace').read()
    for old, new in pairs:
        if new and new in s:
            continue
        if old not in s:
            print('MISS', p, old[:60])
            continue
        s = s.replace(old, new, 1)
    open(p, 'w', encoding='utf-8', newline='').write(s)

def stub(path, content):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, 'w', encoding='utf-8', newline='').write(content)

# --- 1. real source fix: std::string -> const char* for the flex wrapper ---
rw('giac-port/input_lexer.cc', [
    ('YY_BUFFER_STATE state=giac_yy_scan_string(lexer_string,scanner);',
     'YY_BUFFER_STATE state=giac_yy_scan_string(lexer_string.c_str(),scanner);'),
])

# --- 2. giac-port/myostream.h: my_ostream = std::ostream typedef ---
rw('giac-port/myostream.h', [
    ('  class my_ostream: public std::ostream {\n'
     '  public:\n'
     '    template <typename T>\n'
     '    friend my_ostream & operator<<(my_ostream &, const T &);\n'
     '    // Additional overload to handle ostream specific io manipulators \n'
     '    friend my_ostream & operator<<(my_ostream &, std::ostream & (*)(std::ostream &));\n'
     '    //my_ostream do not own ostream* os... Caller must handle delete\n'
     '    my_ostream(std::ostream * os) : std::ostream(os->rdbuf()) { }\n'
     '    my_ostream(std::streambuf * sb) : std::ostream(sb) { }\n'
     '    virtual ~my_ostream() { }\n'
     '  };',
     '  /* ESP32_PORT: kglobal.cc:1086 assigns &cout (std::ostream*) to a\n'
     '     my_ostream*/stdostream*; the class wrapper rejects that. A typedef\n'
     '     keeps logptr/declarations consistent. */\n'
     '  typedef std::ostream my_ostream;\n'
     '  inline my_ostream & operator<<(my_ostream & out, const double & value){\n'
     '    char buf[50]; my_sprintf(buf, "%f", value); return out << buf; }\n'
     '  inline my_ostream & operator<<(my_ostream & out, const float & value){\n'
     '    char buf[50]; my_sprintf(buf, "%f", value); return out << buf; }\n'
     '  inline my_ostream & operator<<(my_ostream & out, const int & value){\n'
     '    char buf[50]; my_sprintf(buf, "%d", value); return out << buf; }\n'),
])

# --- 3. keypadc.h: KEY_* codes + kb_Data ---
KEYS = [
    'KEY_CTRL_EXE', 'KEY_CTRL_SHIFT', 'KEY_SHUTDOWN', 'KEY_CTRL_EXIT',
    'KEY_CTRL_RIGHT', 'KEY_CTRL_OK', 'KEY_CTRL_DOWN', 'KEY_BOOK',
    'KEY_CTRL_SETUP', 'KEY_CHAR_STORE', 'KEY_CHAR_ANS', 'KEY_CTRL_F',
    'KEY_CTRL_STATS', 'KEY_CTRL_UNDO', 'KEY_CTRL_CLIP', 'KEY_CTRL_PASTE',
    'KEY_SELECT_RIGHT', 'KEY_SHIFT_RIGHT', 'KEY_SELECT_LEFT', 'KEY_CTRL_LEFT',
    'KEY_SHIFT_LEFT', 'KEY_SELECT_UP', 'KEY_CTRL_UP', 'KEY_SELECT_DOWN',
    'KEY_CTRL_DEL', 'KEY_CTRL_SYMB', 'KEY_CTRL_CATALOG', 'KEY_CHAR_CROCHETS',
    'KEY_CTRL_AC', 'KEY_CTRL_QUIT', 'KEY_CTRL_XTT', 'KEY_CTRL_PAGEUP',
    'KEY_CTRL_PAGEDOWN', 'KEY_CTRL_F1', 'KEY_CTRL_F2', 'KEY_CTRL_F3',
    'KEY_CTRL_F4', 'KEY_CTRL_F5', 'KEY_CTRL_F6', 'KEY_CTRL_F7',
    'KEY_CTRL_F8', 'KEY_CTRL_F9', 'KEY_CTRL_F10',
    'KEY_CHAR_PLUS', 'KEY_CHAR_MINUS', 'KEY_CHAR_PMINUS', 'KEY_CHAR_MULT',
    'KEY_CHAR_DIV', 'KEY_CTRL_VARS', 'KEY_CTRL_SD', 'KEY_CTRL_INS',
    'KEY_CHAR_COMMA', 'KEY_CHAR_IMGNRY', 'KEY_CHAR_EQUAL', 'KEY_CHAR_RECIP',
    'KEY_CHAR_SQUARE', 'KEY_CHAR_POWROOT', 'KEY_CHAR_CUBEROOT', 'KEY_CHAR_PI',
    'KEY_CHAR_FRAC', 'KEY_CHAR_POW', 'KEY_CHAR_ROOT', 'KEY_CHAR_THETA',
    'KEY_CHAR_VALR', 'KEY_CHAR_ANGLE', 'KEY_CHAR_LN', 'KEY_CHAR_LOG',
    'KEY_CHAR_EXPN', 'KEY_CHAR_SIN', 'KEY_CHAR_COS', 'KEY_CHAR_TAN',
    'KEY_CHAR_ASIN', 'KEY_CHAR_ACOS', 'KEY_CHAR_ATAN', 'KEY_CTRL_MIXEDFRAC',
    'KEY_CTRL_FRACCNVRT', 'KEY_CTRL_FORMAT', 'KEY_CTRL_FD', 'KEY_CHAR_EXP',
    'KEY_CHAR_LPAR', 'KEY_CHAR_RPAR', 'KEY_CHAR_LBRCKT', 'KEY_CHAR_RBRCKT',
    'KEY_CHAR_LBRACE', 'KEY_CHAR_RBRACE', 'KEY_CHAR_MAT', 'KEY_CHAR_LIST',
    'KEY_CTRL_PRGM', 'KEY_SHIFT_OPTN', 'KEY_CTRL_OPTN',
]
stub('tools/giac-host/stub/sys/keypadc.h',
     '#ifndef STUB_KEYPADC_H\n'
     '#define STUB_KEYPADC_H\n'
     '/* TI-84+ keypad scan codes (subset used by giac). Values only feed\n'
     '   comparisons against GetKey(); on ESP32 GetKey is a stub, so the\n'
     '   numbers never matter. */\n'
     + ''.join('#define %s %d\n' % (k, i + 1) for i, k in enumerate(KEYS)) +
     'extern unsigned char kb_Data[8];\n'
     '#endif\n')

# --- 4. ustl.h: ustl:: -> std:: aliases ---
stub('tools/giac-host/stub/ustl.h',
     '#ifndef STUB_USTL_H\n'
     '#define STUB_USTL_H\n'
     '/* uSTL compatibility: ti-ce textGUI.h does #define std ustl, and\n'
     '   giac kdisplay/kglobal/kprog spell ustl::string / ustl::pair /\n'
     '   ustl::equal_range / ustl::map. Alias them onto libstdc++. */\n'
     '#include <string>\n'
     '#include <vector>\n'
     '#include <utility>\n'
     '#include <algorithm>\n'
     '#include <map>\n'
     'namespace ustl {\n'
     '  using std::string;\n'
     '  using std::vector;\n'
     '  using std::pair;\n'
     '  using std::make_pair;\n'
     '  using std::sort;\n'
     '  using std::equal_range;\n'
     '  using std::map;\n'
     '}\n'
     '#endif\n')

# --- 5. textGUI.h wrapper ---
stub('tools/giac-host/stub/textGUI.h',
     '#ifndef STUB_TEXTGUI_H\n'
     '#define STUB_TEXTGUI_H\n'
     '/* Wrapper around ti-ce-main/src/textGUI.h: it #defines std ustl and\n'
     '   uses COLOR_BLACK/LCD_WIDTH_PX at load time, so pull the stub\n'
     '   macros first, then restore std:: afterwards. */\n'
     '#include "sys/lcd.h"\n'
     '#include "ustl.h"\n'
     '#include "../../ti-ce-main/src/textGUI.h"\n'
     '#undef std\n'
     '#endif\n')

# --- 6. menuGUI.h: Menu/MenuItem/doMenu ---
stub('tools/giac-host/stub/menuGUI.h',
     '#ifndef STUB_MENUGUI_H\n'
     '#define STUB_MENUGUI_H\n'
     '/* Minimal Menu/MenuItem/doMenu: giac only builds a menu, fills\n'
     '   numitems/items/height and calls doMenu; on ESP32 doMenu returns\n'
     '   MENU_RETURN_EXIT so every menu path just falls through. */\n'
     '#define MENUITEM_NORMAL 0\n'
     '#define MENUITEM_CHECKBOX 1\n'
     '#define MENUITEM_SEPARATOR 2\n'
     '#define MENUITEM_VALUE_NONE 0\n'
     '#define MENUITEM_VALUE_CHECKED 1\n'
     'struct MenuItem {\n'
     '  char* text;\n'
     '  int token;\n'
     '  int type;\n'
     '  int value;\n'
     '  int isselected;\n'
     '  short int isfolder;\n'
     '  MenuItem() : text(nullptr), token(0), type(MENUITEM_NORMAL),\n'
     '               value(MENUITEM_VALUE_NONE), isselected(0), isfolder(0) {}\n'
     '};\n'
     'typedef struct Menu {\n'
     '  char* statusText;\n'
     '  char* title;\n'
     '  char* subtitle;\n'
     '  int titleColor;\n'
     '  char* nodatamsg;\n'
     '  int startX;\n'
     '  int startY;\n'
     '  int width;\n'
     '  int height;\n'
     '  int scrollbar;\n'
     '  int scrollout;\n'
     '  int numitems;\n'
     '  int type;\n'
     '  int selection;\n'
     '  int scroll;\n'
     '  int fkeypage;\n'
     '  int numselitems;\n'
     '  int returnOnInfiniteScrolling;\n'
     '  int darken;\n'
     '  int miniMiniTitle;\n'
     '  int pBaRtR;\n'
     '  MenuItem* items;\n'
     '  Menu() : statusText(nullptr), title(nullptr), subtitle(nullptr),\n'
     '           titleColor(0), nodatamsg(nullptr), startX(6), startY(0),\n'
     '           width(28), height(8), scrollbar(1), scrollout(0),\n'
     '           numitems(0), type(0), selection(1), scroll(0), fkeypage(0),\n'
     '           numselitems(0), returnOnInfiniteScrolling(0), darken(0),\n'
     '           miniMiniTitle(0), pBaRtR(0), items(nullptr) {}\n'
     '} Menu;\n'
     '#define MENU_RETURN_EXIT 0\n'
     '#define MENU_RETURN_SELECTION 1\n'
     '#define MENU_RETURN_INSTANT 2\n'
     '#define MENU_RETURN_SCROLLING 3\n'
     'static inline int doMenu(Menu* menu) { (void)menu; return MENU_RETURN_EXIT; }\n'
     '#endif\n')

# --- 7. ce_ui.h: CE stubs + stdostream/my_CERR compat shims ---
stub('tools/giac-host/stub/ce_ui.h',
     '#ifndef STUB_CE_UI_H\n'
     '#define STUB_CE_UI_H\n'
     '/* CE screen / clock / thread surface that giac calls unconditionally.\n'
     '   Every entry is a no-op (or a constant) so the 9 remaining files\n'
     '   compile; none of this code runs on ESP32 -- the CAS core never\n'
     '   calls these paths (they are the TI-CE shell/UI layer). */\n'
     '#include "sys/lcd.h"\n'
     '#include <stdint.h>\n'
     '#include <string>\n'
     '#include <vector>\n'
     '#include <map>\n'
     '/* FL_* colours are plot.h Fl_Color enum values, not macros: defining\n'
     '   them here would break that enum. */\n'
     '#define COLOR_SELECTED 0x7FFF\n'
     '#define TEXT_COLOR_BLACK 0\n'
     '#define TEXT_MODE_NORMAL 0\n'
     '#define MINI_REV 1\n'
     '#define C58 58\n'
     '#define C85 85\n'
     '/* kglobal.cc spells stdostream unguarded; on ESP32_PORT it is never\n'
     '   defined (global.h guards the declaration out), so alias it onto\n'
     '   my_ostream (typedef of std::ostream, see giac-port/myostream.h).\n'
     '   my_CERR is the uppercase spelling kglobal uses for global.h\n'
     '   my_cerr extern. */\n'
     '#define stdostream my_ostream\n'
     '#define my_CERR my_cerr\n'
     'typedef char Char;\n'
     '/* clock layer */\n'
     'extern unsigned rtc_Minutes;\n'
     'extern unsigned rtc_Seconds;\n'
     'static inline void set_time(int h,int m) { (void)h; (void)m; }\n'
     'static inline unsigned millis(void) { return 0; }\n'
     'static inline unsigned RTC_GetTicks(void) { return 0; }\n'
     '/* thread layer */\n'
     'static inline void os_wait_1ms(int ms) { (void)ms; }\n'
     '/* keypad layer */\n'
     'static inline int iskeydown(int k) { (void)k; return 0; }\n'
     '/* 38-link get_tivar (TICE block in kidentificateur) */\n'
     'static inline std::string get_tivar(const char* s) { (void)s; return std::string(); }\n'
     '/* strdup: newlib declares it in <string.h>, but giac TUs include\n'
     '   string.h indirectly; declare it early via the force-included header */\n'
     'extern "C" char* strdup(const char* s);\n'
     'static inline int Setup_GetEntry(unsigned entry) { (void)entry; return 0; }\n'
     '/* pixel layer */\n'
     'static inline void os_set_pixel(int x,int y,unsigned short c) { (void)x;(void)y;(void)c; }\n'
     'static inline unsigned short os_get_pixel(int x,int y) { (void)x;(void)y; return 0; }\n'
     'static inline void os_fill_rect(int x,int y,int w,int h,unsigned short c) { (void)x;(void)y;(void)w;(void)h;(void)c; }\n'
     '/* line / rectangle / circle / arc / polygon layer */\n'
     'static inline void draw_line(int x1,int y1,int x2,int y2,int c) { (void)x1;(void)y1;(void)x2;(void)y2;(void)c; }\n'
     'static inline void draw_rectangle(int x,int y,int w,int h,int c) { (void)x;(void)y;(void)w;(void)h;(void)c; }\n'
     'static inline void draw_circle(int x,int y,int r,int c) { (void)x;(void)y;(void)r;(void)c; }\n'
     'static inline void draw_circle(int x,int y,int r,int c,bool q1,bool q2,bool q3,bool q4) { (void)x;(void)y;(void)r;(void)c;(void)q1;(void)q2;(void)q3;(void)q4; }\n'
     'static inline void draw_arc(int x,int y,int rx,int ry,int c,double a1,double a2) { (void)x;(void)y;(void)rx;(void)ry;(void)c;(void)a1;(void)a2; }\n'
     'static inline void draw_filled_circle(int x,int y,int r,int c) { (void)x;(void)y;(void)r;(void)c; }\n'
     'static inline void draw_filled_circle(int x,int y,int r,int c,bool a,bool b) { (void)x;(void)y;(void)r;(void)c;(void)a;(void)b; }\n'
     'static inline void draw_filled_polygon(const std::vector<std::vector<int> >& v,int xmin,int xmax,int ymin,int ymax,int c) { (void)v;(void)xmin;(void)xmax;(void)ymin;(void)ymax;(void)c; }\n'
     'static inline void draw_polygon(std::vector<std::vector<int> >& v,int c) { (void)v;(void)c; }\n'
     'static inline void draw_menu(int x) { (void)x; }\n'
     '/* text layer: 5-arg (measure) and 6-arg (draw) overloads */\n'
     'static inline int draw_string(int x,int y,int fg,int bg,const char* s) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }\n'
     'static inline int draw_string(int x,int y,int fg,int bg,const char* s,bool) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }\n'
     'static inline int draw_string_small(int x,int y,int fg,int bg,const char* s) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }\n'
     'static inline int draw_string_small(int x,int y,int fg,int bg,const char* s,bool) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }\n'
     'static inline int os_draw_string(int x,int y,int fg,int bg,const char* s) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }\n'
     'static inline int os_draw_string(int x,int y,int fg,int bg,const char* s,bool) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }\n'
     'static inline int os_draw_string_small(int x,int y,int fg,int bg,const char* s) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }\n'
     'static inline int os_draw_string_small(int x,int y,int fg,int bg,const char* s,bool) { (void)x;(void)y;(void)fg;(void)bg;(void)s; return 0; }\n'
     'static inline int os_draw_string_medium(int x,int y,int fg,int bg,const char* s,int mode) { (void)x;(void)y;(void)fg;(void)bg;(void)s;(void)mode; return 0; }\n'
     'static inline void Printmini(int x,int y,const Char* s,int mode) { (void)x;(void)y;(void)s;(void)mode; }\n'
     '#endif\n')

# --- 8. sys/lcd.h: macros + drawRectangle only ---
stub('tools/giac-host/stub/sys/lcd.h',
     '#ifndef STUB_SYS_LCD_H\n'
     '#define STUB_SYS_LCD_H\n'
     '/* Macros only: the Print*, draw_line and Char decls moved out --\n'
     '   their C-linkage decls clashed with the C++ inline stubs. drawRectangle\n'
     '   stays: kmisc.cc defines it, kdisplay.cc calls it. */\n'
     '#define LCD_WIDTH_PX 320\n'
     '#define LCD_HEIGHT_PX 240\n'
     '#define STATUS_AREA_PX 24\n'
     '#define COLOR_WHITE 65535\n'
     '#define COLOR_BLACK 0\n'
     '#define COLOR_RED (31<<11)\n'
     'void drawRectangle(int,int,int,int,int);\n'
     'extern unsigned char lcd_Ram[320*240];\n'
     '#endif\n')

# --- 9. sys/rtc.h: rtc globals only (RTC_GetTicks lives in ce_ui.h) ---
stub('tools/giac-host/stub/sys/rtc.h',
     '#ifndef STUB_SYS_RTC_H\n'
     '#define STUB_SYS_RTC_H\n'
     '#include <stdint.h>\n'
     'extern unsigned rtc_Minutes;\n'
     'extern unsigned rtc_Seconds;\n'
     '#endif\n')

# --- 10. ce_display.h: GetKey takes the key pointer (kprog/kti89 call GetKey(&key)) ---
rw('tools/giac-host/stub/ce_display.h', [
    ('static inline int  GetKey(void) { return 0; }',
     'static inline void GetKey(int *key) { (void)key; }'),
])

# --- 11. giac_esp32.h: force-include the new stubs ---
rw('tools/giac-host/stub/giac_esp32.h', [
    ('#include "ce_ui.h"\n#include "sys/keypadc.h"\n',
     '#include "ce_ui.h"\n#include "sys/keypadc.h"\n#include "ce_display.h"\n#include "ustl.h"\n'),
])

print('patched p7 v5')
