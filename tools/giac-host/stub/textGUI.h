#ifndef STUB_TEXTGUI_H
#define STUB_TEXTGUI_H
/* Wrapper around ti-ce-main/src/textGUI.h: it #defines std ustl and
   uses COLOR_BLACK/LCD_WIDTH_PX at load time, so pull the stub
   macros first, then restore std:: afterwards. */
#include "sys/lcd.h"
#include "ustl.h"
#include "../../ti-ce-main/src/textGUI.h"
#undef std
#endif
