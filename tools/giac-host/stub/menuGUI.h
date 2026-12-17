#ifndef STUB_MENUGUI_H
#define STUB_MENUGUI_H
/* Minimal Menu/MenuItem/doMenu: giac only builds a menu, fills
   numitems/items/height and calls doMenu; on ESP32 doMenu returns
   MENU_RETURN_EXIT so every menu path just falls through. */
#define MENUITEM_NORMAL 0
#define MENUITEM_CHECKBOX 1
#define MENUITEM_SEPARATOR 2
#define MENUITEM_VALUE_NONE 0
#define MENUITEM_VALUE_CHECKED 1
struct MenuItem {
  char* text;
  int token;
  int type;
  int value;
  int isselected;
  short int isfolder;
  MenuItem() : text(nullptr), token(0), type(MENUITEM_NORMAL),
               value(MENUITEM_VALUE_NONE), isselected(0), isfolder(0) {}
};
typedef struct Menu {
  char* statusText;
  char* title;
  char* subtitle;
  int titleColor;
  char* nodatamsg;
  int startX;
  int startY;
  int width;
  int height;
  int scrollbar;
  int scrollout;
  int numitems;
  int type;
  int selection;
  int scroll;
  int fkeypage;
  int numselitems;
  int returnOnInfiniteScrolling;
  int darken;
  int miniMiniTitle;
  int pBaRtR;
  MenuItem* items;
  Menu() : statusText(nullptr), title(nullptr), subtitle(nullptr),
           titleColor(0), nodatamsg(nullptr), startX(6), startY(0),
           width(28), height(8), scrollbar(1), scrollout(0),
           numitems(0), type(0), selection(1), scroll(0), fkeypage(0),
           numselitems(0), returnOnInfiniteScrolling(0), darken(0),
           miniMiniTitle(0), pBaRtR(0), items(nullptr) {}
} Menu;
#define MENU_RETURN_EXIT 0
#define MENU_RETURN_SELECTION 1
#define MENU_RETURN_INSTANT 2
#define MENU_RETURN_SCROLLING 3
static inline int doMenu(Menu* menu) { (void)menu; return MENU_RETURN_EXIT; }
#endif
